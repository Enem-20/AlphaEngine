#pragma once
#include "EditorProject.hpp"

#include "Project.hpp"
#include "MaterialPicker.hpp"
#include "InspectorDropdown.hpp"
#include "InspectorField.hpp"
#include "Surface.hpp"
#include <cctype>

namespace Editor {
class ComponentInspector {
    using Component = Alpha::Engine::Levels::Component;
    using Property = Alpha::Engine::Levels::Property;
    enum class Tab { Transform, Attached, Add };
    Tab tab_{};
    std::vector<Component> choices_;
    std::string filter_;
    int first_{};
    InspectorDropdown dropdown_;
    std::string openComponent_, openField_;
    std::vector<const ComponentChoice*> options_;
    std::vector<std::string_view> labels_;
    int chosen_{-1}, page_{}, objectId_{};
    unsigned revision_{};
    bool anchored_{};

    std::vector<ComponentSource> sources_;
    static std::filesystem::path folder(std::string_view type) {
        return type.starts_with("UI/") ? "src/ui" : "src/scripts/lua";
    }
    void scan() {
        choices_.clear();
        for (const auto& source : sources_)
            choices_.push_back(source.value);
        namespace fs = std::filesystem;
        if (Editor::project.lua) for (auto prefix : {"Lua/", "UI/"}) {
            const auto root = Editor::project.root / folder(prefix);
            std::error_code ec;
            for (fs::recursive_directory_iterator i(root, ec), end; !ec && i != end; i.increment(ec)) {
                if (i->path().extension() == ".lua" && !i->is_symlink(ec) && i->is_regular_file(ec))
                    choices_.emplace_back(prefix + i->path().lexically_relative(root).generic_string());
            }
        }
        std::ranges::sort(choices_, {}, &Component::type);
    }

  public:
    void open() {
        closeChoices();
        scan();
        tab_ = Tab::Add;
        first_ = 0;
        filter_.clear();
    }

  private:
    static bool matches(const std::string& text, const std::string& query) {
        return query.empty() || std::search(text.begin(), text.end(), query.begin(), query.end(),
                                            [](unsigned char a, unsigned char b) {
                                                return std::tolower(a) == std::tolower(b);
                                            }) != text.end();
    }
    void page(Surface& ui, int x, int width, int count, int rows) {
        first_ += ui.scroll({x - 12, 148, width + 24, ui.height - 171});
        first_ = std::clamp(first_, 0, std::max(0, count - rows));
        if (count <= rows)
            return;
        const int y = ui.height - 53;
        if (ui.button({x, y, 50, 23}, "Prev", false, first_ > 0))
            first_ = std::max(0, first_ - rows);
        if (ui.button({x + width - 50, y, 50, 23}, "Next", false, first_ + rows < count))
            first_ = std::min(count - rows, first_ + rows);
        ui.text({x + 50, y, width - 100, 23}, std::to_string(first_ + 1) + " / " + std::to_string(count),
                0xaaaaaa, true);
    }
    static std::string number(double value) {
        char buffer[48];
        auto end = std::to_chars(buffer, buffer + sizeof(buffer), value);
        return {buffer, end.ptr};
    }

  public:
    bool choicesOpen() const { return dropdown_.active(); }
    void closeChoices() {
        dropdown_.close();
        options_.clear();
        labels_.clear();
    }
    void beginChoices() { anchored_ = false; }
    void drawChoices(Surface& ui, Document& doc, Window* window, auto&& apply) {
        if (!choicesOpen()) return;
        auto* object = doc.edit.object();
        if (!anchored_ || !object || object->id != objectId_ || doc.edit.page != page_ ||
            doc.history().head() != revision_) {
            closeChoices();
            return;
        }
        const int index = dropdown_.draw(ui, labels_, chosen_, window);
        if (index >= 0)
            apply(InspectorField::component(openComponent_, openField_), options_[index]->value);
        if (!choicesOpen()) closeChoices();
    }
    const auto& available() {
        if (choices_.empty())
            scan();
        return choices_;
    }
    void invalidate() {
        if (tab_ == Tab::Add)
            scan();
        else
            choices_.clear();
    }
    MaterialPicker materials;
    bool createRequested{};
    std::filesystem::path requested;
    unsigned line{};
    const ComponentSource* find(std::string_view type) const {
        for (const auto& src : sources_)
            if (src.value.type == type)
                return &src;
        return nullptr;
    }
    void refresh(const PlayApi& api, Document& doc) {
        closeChoices();
        std::vector<ComponentSource> next;
        api.describe(next);
        bool stored = false;
        for (auto& scene : doc.edit.data.scenes)
            for (auto& object : scene.objects)
                for (auto& value : object.components) {
                    const auto* old = find(value.type);
                    if (!old)
                        continue;
                    const auto match = std::ranges::find_if(
                        next, [&](const auto& src) { return src.value.type == value.type; });
                    if (match == next.end() || std::ranges::equal(old->value.fields, match->value.fields, {},
                                                                  &Property::name, &Property::name))
                        continue;
                    auto fields = match->value.fields;
                    for (auto& field : fields) {
                        auto saved = std::ranges::find(value.fields, field.name, &Property::name);
                        if (saved != value.fields.end())
                            field.value = saved->value;
                    }
                    if (!stored) {
                        doc.store("Update component fields");
                        stored = true;
                    }
                    value.fields = std::move(fields);
                }
        sources_ = std::move(next);
        for (auto& src : sources_) {
            std::filesystem::path path(src.path);
            path = path.lexically_normal();
            if (path.is_absolute())
                path = path.lexically_relative(Editor::project.root);
            src.path = path.empty() || *path.begin() == ".." ? "" : path.generic_string();
        }
        invalidate();
    }
    void reset() {
        materials.close();
        closeChoices();
        tab_ = Tab::Transform;
        first_ = 0;
    }
    void search(std::string_view value) {
        if (filter_ != value) {
            filter_ = value;
            first_ = 0;
        }
    }
    bool draw(Surface& ui, Document& doc, int x, int w, GameObject* live, std::string& focus,
              std::string& draft, auto&& input, auto&& numeric) {
        auto& entries = doc.edit.object()->components;
        auto* renderer = live ? live->getComponent<MeshRenderer>() : nullptr;
        const bool mesh = live ? renderer != nullptr : !doc.edit.object()->model.empty();
        const bool edit = !live;
        if (!edit) closeChoices();
        if (ui.button({x + w - 134, 43, 134, 24}, tab_ == Tab::Add ? "Cancel" : "+ Add Component",
                      tab_ == Tab::Add, edit)) {
            if (tab_ == Tab::Add) {
                tab_ = Tab::Attached;
                focus.clear();
                first_ = 0;
            } else {
                open();
                focus = "Search";
                draft.clear();
            }
        }
        if (ui.button({x, 148, w * 2 / 5, 26}, "Transform", tab_ == Tab::Transform))
            reset();
        if (ui.button({x + w * 2 / 5 + 1, 148, w - w * 2 / 5 - 1, 26},
                      "Components (" + std::to_string(entries.size() + unsigned(mesh)) + ")", tab_ != Tab::Transform)) {
            closeChoices();
            tab_ = Tab::Attached;
            first_ = 0;
        }
        if (tab_ == Tab::Transform)
            return false;
        if (tab_ == Tab::Add) {
            if (focus == "Search")
                search(draft);
            input(186, "Search", filter_, "Search");
            if (ui.button({x + w - 58, ui.height - 84, 58, 24}, "+ New", false, edit))
                createRequested = true;
            auto available = [&](const auto& entry) {
                if (doc.catalog && !doc.catalog->allow(entry, entries)) return false;
                const auto& object = *doc.edit.object();
                if ((entry.type == "Camera3D" && object.role != "Camera") ||
                    (entry.type == "RigidBody2D" && object.spatial()) ||
                    (entry.type == "RigidBody3D" && (!object.spatial() || object.role == "Camera")))
                    return false;
                return matches(entry.type, filter_);
            };
            const int count = int(std::ranges::count_if(choices_, available));
            int rows = std::max(1, (ui.height - 308) / 30);
            page(ui, x, w, count, rows);
            if (!count)
                ui.text({x, 220, w, 24}, "No matching components", 0xaaaaaa);
            int index = 0;
            for (const auto& entry : choices_) {
                if (!available(entry))
                    continue;
                int row = index++ - first_;
                if (row < 0 || row >= rows)
                    continue;
                bool added = std::ranges::find(entries, entry.type, &Component::type) != entries.end();
                Box item{x, 220 + row * 30, w, 27};
                if (ui.button(item, entry.type + (added ? "  (added)" : ""), false, edit && !added)) {
                    doc.store("Add " + entry.type);
                    entries.push_back(entry);
                    tab_ = Tab::Attached;
                    focus.clear();
                    first_ = int(entries.size()) * 2;
                    for (const auto& c : entries)
                        first_ += int(c.fields.size()) + int(c.type.starts_with("UI/"));
                    break;
                }
            }
            return true;
        }
        if (entries.empty() && !mesh)
            ui.text({x, 186, w, 24}, "No added components", 0xaaaaaa);
        int count = int(entries.size()) * 2 + (mesh ? 3 : 0);
        for (const auto& c : entries)
            count += int(c.fields.size()) + int(c.type.starts_with("UI/"));
        int rows = std::max(1, (ui.height - 245) / 30);
        page(ui, x, w, count, rows);
        int row = -first_;
        if (mesh) {
            if (row >= 0 && row < rows) {
                ui.fill({x, 186 + row * 30, w, 26}, 0x2a2a2a);
                ui.text({x + 6, 186 + row * 30, w - 12, 26}, "MeshRenderer", 0xeeeeee);
            }
            ++row;
            if (row >= 0 && row < rows) {
                const auto& path = renderer ? renderer->model.path : doc.edit.object()->model;
                ui.text({x, 186 + row * 30, w, 24}, std::filesystem::path(path).filename().string(), 0xadc9e4);
            }
            ++row;
            if (row >= 0 && row < rows) {
                const auto* paint = live ? live->getComponent<Material>() : nullptr;
                materials.field(ui, x, 186 + row * 30, w, paint ? paint->source : doc.edit.object()->material, edit);
            }
            ++row;
        }
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (row >= rows)
                break;
            if (row >= 0) {
                int y = 186 + row * 30;
                ui.fill({x, y, w, 26}, 0x2a2a2a);
                ui.text({x + 6, y, w - 80, 26}, it->type, 0xeeeeee);
                if (ui.button({x + w - 69, y + 1, 68, 24}, "Remove", false, edit)) {
                    closeChoices();
                    doc.store("Remove " + it->type);
                    entries.erase(it);
                    return true;
                }
            }
            ++row;
            if (it->type.starts_with("UI/")) {
                if (row >= 0 && row < rows)
                    materials.field(ui, x, 186 + row * 30, w, it->material, edit, it->type);
                ++row;
            }
            const auto* source = find(it->type);
            for (auto& field : it->fields) {
                const int fieldRow = row++;
                if (fieldRow < 0 || fieldRow >= rows)
                    continue;
                const int y = 186 + fieldRow * 30;
                const auto options = source ? std::ranges::count(source->choices, field.name, &ComponentChoice::field) : 0;
                const auto value = doc.catalog ? doc.catalog->current(live, *it, field) : field.value;
                if (!options) {
                    const ComponentNumber* number = nullptr;
                    if (source) {
                        const auto found = std::ranges::find(source->numbers, field.name, &ComponentNumber::field);
                        if (found != source->numbers.end()) number = &*found;
                    }
                    numeric(y, field.name, value, it->type, number);
                    continue;
                }
                const bool expanded = choicesOpen() && openComponent_ == it->type && openField_ == field.name;
                const auto selected = std::ranges::find_if(source->choices, [&](const auto& choice) {
                    return choice.field == field.name && choice.value == value;
                });
                auto label = selected == source->choices.end() ? number(value) : selected->label;
                const Box box{x + 73, y, w - 73, 24};
                ui.text({x, y, 69, 24}, field.name, 0xcccccc);
                ui.fill(box, expanded ? 0x325d89 : ui.hover(box) && edit ? 0x404040 : 0x242424);
                ui.outline(box, expanded ? 0x467dae : 0x1b1b1b);
                ui.text({box.x + 6, y, box.w - 29, 24}, label, edit ? 0xe0e0e0 : 0x808080);
                for (int i = 0; i < 4; ++i)
                    ui.fill({x + w - 17 + i, y + 10 + i, 8 - i * 2, 1}, edit ? 0xd0d0d0 : 0x808080);
                if (expanded) {
                    anchored_ = true;
                    dropdown_.place(ui.absolute(box));
                } else if (edit && ui.click(box)) {
                    focus.clear();
                    openComponent_ = it->type;
                    openField_ = field.name;
                    objectId_ = doc.edit.object()->id;
                    page_ = doc.edit.page;
                    revision_ = doc.history().head();
                    chosen_ = -1;
                    for (const auto& option : source->choices) {
                        if (option.field != field.name) continue;
                        if (option.value == value) chosen_ = int(options_.size());
                        options_.push_back(&option);
                        labels_.push_back(option.label);
                    }
                    anchored_ = true;
                    dropdown_.open(ui.absolute(box), std::max(0, chosen_));
                }
            }
            if (row >= 0 && row < rows) {
                auto* src = find(it->type);
                std::filesystem::path path;
                if (src)
                    path = src->path;
                else if (it->type.starts_with("UI/") || it->type.starts_with("Lua/"))
                    path = folder(it->type) / it->type.substr(it->type.find('/') + 1);
                auto label = path.generic_string();
                if (src && src->line)
                    label += ":" + std::to_string(src->line);
                if (ui.button({x, 186 + row * 30, w, 24}, label.empty() ? "Source unavailable" : label, false,
                              edit && !path.empty())) {
                    requested = path;
                    line = src ? src->line : 1;
                }
            }
            ++row;
        }
        return true;
    }
};
}
