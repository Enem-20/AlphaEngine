#pragma once
#include "EditorProject.hpp"

#include "ComponentAttachment.hpp"
#include "MaterialPicker.hpp"
#include "Dropdown.hpp"
#include "InspectorField.hpp"
#include "Surface.hpp"
#include <cctype>
#include <span>

namespace Editor {
class ComponentInspector {
    using Component = Alpha::Engine::Levels::Component;
    using Property = Alpha::Engine::Levels::Property;
    enum class Tab { Attached, Add };
    Tab tab_{Tab::Attached};
    std::vector<Component> choices_;
    std::string filter_;
    int first_{};
    Dropdown dropdown_;
    std::string openComponent_, openField_;
    std::vector<const ComponentChoice*> options_;
    std::vector<std::string_view> labels_;
    int chosen_{-1}, page_{}, objectId_{};
    std::uint64_t revision_{};
    bool anchored_{};

    std::vector<ComponentSource> sources_;
    static std::filesystem::path folder(std::string_view type) {
        return type.starts_with("UI/") ? "src/ui" : "src/scripts/lua";
    }
    void scan() {
        choices_.clear();
        for (const auto& source : sources_)
            if (!Authoring::SceneSchema::transform(source.value.type) && !Authoring::SceneSchema::renderer(source.value.type))
                choices_.push_back(source.value);
        namespace fs = std::filesystem;
        choices_.emplace_back("Rectangle");
        choices_.emplace_back("Primitive3D");
        const auto assets = Editor::project.root / "assets";
        std::error_code error;
        if (!fs::is_symlink(assets / "models", error)) {
            for (fs::recursive_directory_iterator i(assets / "models", error), end; !error && i != end; i.increment(error)) {
                if (i->is_symlink(error) || !i->is_regular_file(error)) continue;
                auto path = i->path().lexically_relative(assets).generic_string();
                if (modelPath(path))
                    choices_.push_back({"MeshRenderer", {{"model", 0, std::move(path)}}});
            }
        }
        if (Editor::project.lua) for (auto prefix : {"Lua/", "UI/"}) {
            const auto root = Editor::project.root / folder(prefix);
            std::error_code ec;
            for (fs::recursive_directory_iterator i(root, ec), end; !ec && i != end; i.increment(ec)) {
                if ((i->path().extension() == ".lua" ||
                     (std::string_view(prefix) == "UI/" && i->path().extension() == ".json" &&
                      !i->path().filename().string().ends_with(".ui.json"))) && !i->is_symlink(ec) && i->is_regular_file(ec))
                    choices_.emplace_back(prefix + i->path().lexically_relative(root).generic_string());
            }
        }
        std::ranges::sort(choices_, {}, &Component::type);
    }

  public:
    bool adding() const { return tab_ == Tab::Add; }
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
    void page(Surface& ui, int x, int top, int width, int count, int rows) {
        first_ += ui.scroll({x - 12, top, width + 24, std::max(0, ui.height - top - 75)});
        first_ = std::clamp(first_, 0, std::max(0, count - rows));
        if (count <= rows)
            return;
        const int y = ui.height - 53;
        if (ui.button({x, y, 50, 23}, "Prev", false, first_ > 0))
            first_ = std::max(0, first_ - rows);
        if (ui.button({x + width - 50, y, 50, 23}, "Next", false, first_ + rows < count))
            first_ = std::min(count - rows, first_ + rows);
        ui.text({x + 50, y, width - 100, 23}, std::to_string(first_ + 1) + " / " + std::to_string(count),
                Palette::muted, true);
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
            doc.revision() != revision_) {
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
    bool createRequested{}, createUIRequested{};
    std::filesystem::path requested;
    unsigned line{};
    std::span<const ComponentSource> sources() const { return sources_; }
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
                            field = *saved;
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
        tab_ = Tab::Attached;
        first_ = 0;
    }
    void reveal(const Object& object, std::string_view type) {
        reset();
        for (const auto& c : object.components) {
            if (c.type == type) break;
            first_ += 2 + int(c.fields.size()) + int(c.type.starts_with("UI/"));
        }
    }
    std::string previewRequested, keepRequested, attachmentError;
    void search(std::string_view value) {
        if (filter_ != value) {
            filter_ = value;
            first_ = 0;
        }
    }
    bool draw(Surface& ui, Document& doc, int x, int w, int top, GameObject* live, std::string& focus,
              std::string& draft, auto&& input, auto&& numeric, auto&& custom) {
        auto& entries = doc.edit.object()->components;
        const bool edit = !live;
        ui.separator({x - 7, top - 3, w + 14, 3});
        ui.text({x, top, w - 140, 26}, live ? "Live components" : "Components", Palette::heading);
        if (ui.button({x + w - 134, top + 1, 134, 24}, tab_ == Tab::Add ? "Cancel" : "+ Add Component",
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
        const int listTop = top + 34;
        auto hasMaterial = [](const auto& c) {
            return c.type.starts_with("UI/") || Authoring::SceneSchema::renderer(c.type);
        };
        if (tab_ == Tab::Add) {
            if (focus == "Search")
                search(draft);
            input(listTop, "Search", filter_, "Search");
            if (ui.button({x + w - 58, ui.height - 84, 58, 24}, "+ New", false, edit))
                createRequested = true;
            if (Editor::project.lua && ui.button({x + w - 124, ui.height - 84, 62, 24}, "+ UI", false, edit))
                createUIRequested = true;
            auto available = [&](const auto& entry) {
                if (ComponentAttachment::check(doc, *doc.edit.object(), entry) == ComponentAttachment::Check::Forbidden) return false;
                return matches(entry.type, filter_) ||
                       (entry.type == "MeshRenderer" && matches(*entry.fields.front().text, filter_));
            };
            const int count = int(std::ranges::count_if(choices_, available));
            int rows = std::max(1, (ui.height - listTop - 150) / 30);
            page(ui, x, listTop + 34, w, count, rows);
            if (!count)
                ui.text({x, listTop + 34, w, 24}, "No matching components", Palette::muted);
            int index = 0;
            for (const auto& entry : choices_) {
                if (!available(entry))
                    continue;
                int row = index++ - first_;
                if (row < 0 || row >= rows)
                    continue;
                const bool added = ComponentAttachment::check(doc, *doc.edit.object(), entry) == ComponentAttachment::Check::Duplicate;
                auto label = entry.type;
                if (entry.type == "MeshRenderer") label += " / " + entry.fields.front().text->substr(7);
                Box item{x, listTop + 34 + row * 30, w, 27};
                if (ui.button(item, label + (added ? "  (added)" : ""), false, edit && !added)) {
                    if (auto status = ComponentAttachment::apply(doc, *doc.edit.object(), entry); !status) {
                        attachmentError = status.error();
                        return true;
                    }
                    tab_ = Tab::Attached;
                    focus.clear();
                    first_ = int(entries.size()) * 2;
                    for (const auto& c : entries)
                        first_ += int(c.fields.size()) + int(hasMaterial(c));
                    break;
                }
            }
            return true;
        }
        if (entries.empty())
            ui.text({x, listTop, w, 24}, "No added components", Palette::muted);
        int count = int(entries.size()) * 2;
        for (const auto& c : entries)
            count += int(c.fields.size()) + int(hasMaterial(c));
        int rows = std::max(1, (ui.height - listTop - 75) / 30);
        page(ui, x, listTop, w, count, rows);
        int row = -first_;
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (row >= rows)
                break;
            const int end = std::min(rows, row + 2 + int(it->fields.size()) + int(hasMaterial(*it)));
            if (end > 0) {
                const int start = std::max(0, row);
                const bool link = edit && it->type.starts_with("UI/");
                ui.group({x - 7, listTop + start * 30, w + 14, (end - start) * 30 - 2},
                         row < 0 || link ? std::string_view{} : std::string_view(it->type), 75);
            }
            if (row >= 0) {
                int y = listTop + row * 30;
                if (edit && it->type.starts_with("UI/")) {
                    if (ui.button({x, y, w - 72, 25}, "View " + it->type)) previewRequested = it->type;
                }
                const bool lastLens = it->type == "Camera3D" && doc.edit.object()->parts.legacyCamera == false &&
                                      !doc.edit.scene().canDetachCamera(doc.edit.index);
                if (live) {
                    const bool canKeep = !it->fields.empty() && find(it->type) &&
                        InspectorField::component(it->type, it->fields.front().name).liveEditable();
                    if (ui.button({x + w - 69, y + 1, 68, 24}, "Keep", false, canKeep)) keepRequested = it->type;
                } else if (ui.button({x + w - 69, y + 1, 68, 24}, "Remove", false, !lastLens)) {
                    closeChoices();
                    doc.store("Remove " + it->type);
                    entries.erase(it);
                    return true;
                }
            }
            ++row;
            if (hasMaterial(*it)) {
                if (row >= 0 && row < rows)
                    materials.field(ui, x, listTop + row * 30, w, it->material, edit, it->type);
                ++row;
            }
            const auto* source = find(it->type);
            for (auto& field : it->fields) {
                const int fieldRow = row++;
                if (fieldRow < 0 || fieldRow >= rows)
                    continue;
                const int y = listTop + fieldRow * 30;
                if (edit && custom({x, y, w, 24}, it->type, field.name)) continue;
                if (field.text) {
                    const auto address = InspectorField::component(it->type, field.name);
                    if (it->type == "Primitive3D" && field.name == "shape") {
                        ui.text({x, y, 69, 24}, "Shape", Palette::secondary);
                        if (ui.button({x + 73, y, w - 73, 24}, *field.text, false, edit)) {
                            doc.store("Change shape");
                            *field.text = *field.text == "Pyramid" ? "Cube" : "Pyramid";
                        }
                        continue;
                    }
                    if (live && doc.catalog && doc.catalog->currentText)
                        input(y, field.name, doc.catalog->currentText(live, *it, field), address);
                    else input(y, field.name, *field.text, address);
                    continue;
                }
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
                const bool canChoose = edit || (doc.catalog && doc.catalog->assign &&
                                                InspectorField::component(it->type, field.name).liveEditable());
                const auto selected = std::ranges::find_if(source->choices, [&](const auto& choice) {
                    return choice.field == field.name && choice.value == value;
                });
                auto label = selected == source->choices.end() ? number(value) : selected->label;
                const Box box{x + 73, y, w - 73, 24};
                ui.text({x, y, 69, 24}, field.name, Palette::secondary);
                ui.fill(box, expanded ? Palette::accent : ui.hover(box) && canChoose ? Palette::button : Palette::field);
                ui.outline(box, expanded ? Palette::focus : Palette::border);
                ui.text({box.x + 6, y, box.w - 29, 24}, label, canChoose ? Palette::text : Palette::disabled);
                for (int i = 0; i < 4; ++i)
                    ui.fill({x + w - 17 + i, y + 10 + i, 8 - i * 2, 1}, canChoose ? Palette::text : Palette::disabled);
                if (expanded) {
                    anchored_ = true;
                    dropdown_.place(ui.absolute(box));
                } else if (canChoose && ui.click(box)) {
                    focus.clear();
                    openComponent_ = it->type;
                    openField_ = field.name;
                    objectId_ = doc.edit.object()->id;
                    page_ = doc.edit.page;
                    revision_ = doc.revision();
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
                if (ui.button({x, listTop + row * 30, w, 24}, label.empty() ? "Source unavailable" : label, false,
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
