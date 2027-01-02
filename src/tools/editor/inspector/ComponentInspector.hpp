#pragma once
#include "EditorProject.hpp"

#include "ComponentAttachment.hpp"
#include "ComponentGroups.hpp"
#include "MaterialPicker.hpp"
#include "MegaDriveInspector.hpp"
#include "Dropdown.hpp"
#include "InspectorField.hpp"
#include "ObjectReferencePicker.hpp"
#include "ReplicationInspector.hpp"
#include "Surface.hpp"
#include <cctype>
#include <span>

namespace Editor {
struct ComponentHeader {
    Box title, action;
    bool compact;

    void caption(Surface& ui) const { ui.text(title, "Components", Palette::heading); }
    bool add(Surface& ui, bool edit) const {
        if (edit) return ui.button(action, compact ? "+ Add" : "+ Add Component");
        ui.text(action, "Live", Palette::heading, true);
        return false;
    }
};

struct ComponentSection {
    static constexpr int headerHeight = 34;
    int x, w, top;
    int toolbar = top;

    constexpr Box group(int y, int height) const { return {x - 3, y, w + 6, height}; }
    void frame(Surface& ui, int bottom) const {
        ui.outline({x - 7, top, w + 14, bottom - top}, Palette::focus);
    }
    ComponentHeader header(Surface& ui, bool showAdd) const {
        const bool compact = !showAdd || w < 260;
        const int width = compact ? 72 : 134;
        ui.fill({x - 7, toolbar, w + 14, headerHeight - 2}, Palette::section);
        return {{x, toolbar + 4, w - width - 6, 24}, {x + w - width, toolbar + 4, width, 24}, compact};
    }
    void required(Surface& ui, int y) const {
        const Box badge{x + w - 69, y + 3, 68, 19};
        ui.fill(badge, Palette::section);
        ui.text(badge, "Required", Palette::heading, true);
    }
};

class ComponentInspector {
    using Component = Alpha::Engine::Levels::Component;
    using Property = Alpha::Engine::Levels::Property;
    using Group = ComponentGroups::Group;
    using Check = ComponentAttachment::Check;
    enum class Tab { Attached, Filter, Add };
    Tab tab_{Tab::Attached};
    Group group_{Group::All};
    ProjectGroups projectGroups_;
    unsigned section_{};
    bool choosingSection_{};
    struct Candidate {
        Group group;
        unsigned section;
        Check check{Check::Forbidden};
    };
    std::vector<Candidate> candidates_;
    std::vector<Component> choices_;
    std::string filter_;
    int first_{};
    Dropdown dropdown_;
    ObjectReferencePicker references_;
    int draggedObject_{}, hiddenObject_{-1};
    std::string openComponent_, openField_;
    std::vector<const ComponentChoice*> options_;
    std::vector<std::string_view> labels_;
    int chosen_{-1}, page_{}, objectId_{};
    std::uint64_t revision_{};
    bool anchored_{};

    std::vector<ComponentSource> sources_;
    static bool hasMaterial(const Component& c) {
        return c.type.starts_with("UI/") || Authoring::SceneSchema::renderer(c.type);
    }
    int replicationRows(const Object& object, const Component& c) const {
        return ReplicationInspector::extraRows(object, c, [&](auto type) { return find(type); });
    }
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
        std::ranges::sort(choices_, [](const Component& a, const Component& b) {
            if (a.type == "MeshRenderer" && b.type == a.type)
                return a.fields.front().text < b.fields.front().text;
            return a.type < b.type;
        });
        candidates_.clear();
        candidates_.reserve(choices_.size());
        for (const auto& entry : choices_) {
            const auto group = ComponentGroups::of(entry.type);
            candidates_.push_back({group, group == Group::Project ? projectGroups_.section(entry.type) : 0});
        }
    }

    void selectGroup(Group group, unsigned section = ProjectGroups::all) {
        group_ = group;
        section_ = section;
        choosingSection_ = false;
        first_ = 0;
    }
    std::string_view groupName() const {
        if (section_) return projectGroups_.labels[section_];
        return ComponentGroups::labels[group_];
    }

  public:
    bool adding() const { return tab_ == Tab::Add; }
    bool browsing() const { return tab_ != Tab::Attached; }
    void open() {
        closeChoices();
        scan();
        tab_ = Tab::Add;
        selectGroup(Group::All);
        filter_.clear();
    }

  private:
    static bool matches(const std::string& text, const std::string& query) {
        return query.empty() || std::search(text.begin(), text.end(), query.begin(), query.end(),
                                            [](unsigned char a, unsigned char b) {
                                                return std::tolower(a) == std::tolower(b);
                                            }) != text.end();
    }
    static constexpr int createOffset = 84;
    // End the frame after the last visible row or the buttons below the list.
    int page(Surface& ui, int x, int top, int width, int count, int rows, int footer = 75) {
        first_ += ui.scroll({x - 12, top, width + 24, std::max(0, ui.height - top - footer)});
        first_ = std::clamp(first_, 0, std::max(0, count - rows));
        if (count <= rows)
            return adding() ? ui.height - createOffset + 24 + 4 : top + std::max(1, count) * 30 + 2;
        const int y = ui.height - 53;
        if (ui.button({x, y, 50, 23}, "Prev", false, first_ > 0))
            first_ = std::max(0, first_ - rows);
        if (ui.button({x + width - 50, y, 50, 23}, "Next", false, first_ + rows < count))
            first_ = std::min(count - rows, first_ + rows);
        ui.text({x + 50, y, width - 100, 23}, std::to_string(first_ + 1) + " / " + std::to_string(count),
                Palette::muted, true);
        return y + 23 + 4;
    }
    int grid(Surface& ui, const auto& groups, int x, int y, int w, int rows,
             bool showAll, unsigned selected, auto choose) {
        const bool attached = tab_ == Tab::Filter;
        const int columns = w >= (choosingSection_ ? 310 : 260) ? 2 : 1;
        const int count = groups.distinct + int(showAll);
        const int width = (w + 4) / columns - 4;
        const int bottom = page(ui, x, y, w, (count + columns - 1) / columns, rows, attached ? 75 : 114);
        int index = 0;
        for (unsigned i = showAll ? 0 : 1; i < groups.counts.size(); ++i) {
            if (!groups.counts[i]) continue;
            const int row = index / columns - first_, col = index++ % columns;
            if (row < 0 || row >= rows) continue;
            const Box box{x + col * (width + 4), y + row * 30, width, 27};
            const bool active = attached && selected == i;
            const bool clicked = ui.button(box, {}, active);
            ui.text({box.x + 7, box.y, width - 40, box.h}, groups.labels[i]);
            ui.text({box.x + width - 32, box.y, 30, box.h}, std::to_string(groups.counts[i]),
                    active ? Palette::text : Palette::secondary, true);
            if (clicked) {
                choose(i);
                first_ = 0;
                break;
            }
        }
        return bottom;
    }
    int groups(Surface& ui, const ComponentGroups& root, int x, int y, int w, int rows) {
        if (choosingSection_) {
            return grid(ui, projectGroups_, x, y, w, rows, true, section_, [&](unsigned index) {
                selectGroup(Group::Project, index);
                if (tab_ == Tab::Filter) tab_ = Tab::Attached;
            });
        }
        return grid(ui, root, x, y, w, rows, tab_ == Tab::Filter, group_, [&](unsigned index) {
            if (index == Group::Project && projectGroups_.enabled()) {
                choosingSection_ = true;
                return;
            }
            selectGroup(Group(index));
            if (tab_ == Tab::Filter) tab_ = Tab::Attached;
        });
    }
    ComponentGroups prepare(const Document& doc, const Object& object) {
        ComponentGroups result;
        projectGroups_.clearCounts();
        for (std::size_t i = 0; i < choices_.size(); ++i) {
            const auto& entry = choices_[i];
            auto& item = candidates_[i];
            item.check = Check::Forbidden;
            if (filter_.empty()) {
                if (choosingSection_) {
                    if (item.group != Group::Project) continue;
                } else if ((group_ != Group::All && group_ != item.group) ||
                           (section_ && section_ != item.section)) continue;
            } else if (!matches(entry.type, filter_) &&
                       !(item.section && projectGroups_.enabled() &&
                         matches(projectGroups_.labels[item.section], filter_)) &&
                       !(entry.type == "MeshRenderer" && matches(*entry.fields.front().text, filter_))) continue;
            item.check = ComponentAttachment::check(doc, object, entry);
            if (item.check == Check::Forbidden) continue;
            result.add(item.group);
            if (choosingSection_ && item.section) projectGroups_.add(item.section);
        }
        return result;
    }
    void projectShortcuts(Surface& ui, int x, int y, int w) {
        static constexpr auto ranges = std::to_array<std::string_view>({"A-F", "G-L", "M-R", "S-Z"});
        std::array<int, ranges.size()> offsets;
        offsets.fill(-1);
        // Indices refer to the visible list, including disabled entries.
        int index = 0;
        for (std::size_t i = 0; i < choices_.size(); ++i) {
            if (candidates_[i].check == Check::Forbidden) continue;
            const auto& type = choices_[i].type;
            const auto initial = type.empty() ? 0 : std::toupper(static_cast<unsigned char>(type.front()));
            for (unsigned j = 0; j < ranges.size(); ++j) {
                if (initial < ranges[j].front() || initial > ranges[j].back()) continue;
                if (offsets[j] < 0) offsets[j] = index;
                break;
            }
            ++index;
        }
        const int width = (w + 4) / int(ranges.size());
        for (unsigned i = 0; i < ranges.size(); ++i) {
            if (ui.button({x + int(i) * width, y, width - 4, 24}, ranges[i], false, offsets[i] >= 0))
                first_ = offsets[i];
        }
    }
    static std::string number(double value) {
        char buffer[48];
        auto end = std::to_chars(buffer, buffer + sizeof(buffer), value);
        return {buffer, end.ptr};
    }

  public:
    bool referenceOpen() const { return references_.active(); }
    bool choicesOpen() const { return dropdown_.active() || referenceOpen(); }
    void closeChoices() {
        references_.close();
        dropdown_.close();
        options_.clear();
        labels_.clear();
    }
    void beginChoices(int hidden = -1) {
        anchored_ = false;
        draggedObject_ = 0;
        hiddenObject_ = hidden;
    }
    void dragObject(int id) {
        if (id) references_.cancelDrag();
        draggedObject_ = id;
    }
    void cancelReferenceDrag() { references_.cancelDrag(); }
    bool hasObjectReferences(const Object& object) const {
        return std::ranges::any_of(object.components, [&](const auto& component) {
            const auto* source = find(component.type);
            return source && !source->objectReferences.empty();
        });
    }
    void referenceSource(Surface& ui, Document& doc, Box header, std::string_view type) {
        if (!ui.hover(header) || !doc.edit.object() || !hasObjectReferences(*doc.edit.object())) return;
        references_.source(ui, doc, header, doc.edit.object()->id, type);
    }
    void drawChoices(Surface& ui, Document& doc, Window* window, auto&& apply,
                     std::span<const TextInput::Input> events = {}) {
        if (!choicesOpen()) return;
        auto* object = doc.edit.object();
        if (!anchored_ || !object || object->id != objectId_ || doc.edit.page != page_ ||
            doc.revision() != revision_) {
            closeChoices();
            return;
        }
        if (referenceOpen()) {
            const int id = references_.draw(ui, doc, window, events);
            if (id >= 0) apply(InspectorField::component(openComponent_, openField_), double(id));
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
        // Section indices belong to one module generation.
        if (choosingSection_ || section_) selectGroup(Group::All);
        projectGroups_.bind(sources_);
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
        selectGroup(Group::All);
    }
    void reveal(const Object& object, std::string_view type) {
        reset();
        for (const auto& c : object.components) {
            if (c.type == type) break;
            first_ += 2 + int(c.fields.size()) + int(hasMaterial(c));
            if (c.type == "NetworkIdentity") first_ += replicationRows(object, c);
        }
    }
    std::string previewRequested, keepRequested, attachmentError;
    void search(std::string_view value) {
        if (filter_ != value) {
            filter_ = value;
            first_ = 0;
        }
    }
    bool draw(Surface& ui, Document& doc, ComponentSection section, GameObject* live, std::string& focus,
              std::string& draft, auto&& input, auto&& numeric, auto&& custom,
              const MegaDriveInspector* megaDrive = nullptr) {
        const int x = section.x, w = section.w;
        auto& object = *doc.edit.object();
        auto& entries = object.components;
        const bool edit = !live;
        if (!edit && adding()) reset();
        if (!draggedObject_) draggedObject_ = references_.drag(ui, doc);
        const auto header = section.header(ui, edit && !adding());
        if (adding() ? ui.button(header.action, "Cancel", true) : header.add(ui, edit)) {
            if (tab_ == Tab::Add) {
                reset();
                focus.clear();
            } else {
                open();
                focus = "Search";
                draft.clear();
            }
        }
        const int listTop = section.toolbar + ComponentSection::headerHeight;
        const auto title = header.title;
        if (tab_ == Tab::Add) {
            if (focus == "Search")
                search(draft);
            if (group_ == Group::All && !choosingSection_ && filter_.empty()) {
                ui.text(title, "Groups", Palette::heading);
            } else {
                const auto name = !filter_.empty() ? std::string_view("Results") :
                                  choosingSection_ ? ComponentGroups::labels[Group::Project] : groupName();
                if (ui.button({x, title.y, 24, 24}, "<")) {
                    if (filter_.empty()) {
                        const bool backToProject = group_ == Group::Project && !choosingSection_ && projectGroups_.enabled();
                        selectGroup(Group::All);
                        choosingSection_ = backToProject;
                    }
                    first_ = 0;
                    filter_.clear();
                    draft.clear();
                    focus = "Search";
                }
                ui.text({x + 30, title.y, title.w - 30, 24}, name, Palette::heading);
            }
            input(listTop, "Search", filter_, "Search");
            if (ui.button({x + w - 58, ui.height - createOffset, 58, 24}, "+ New", false, edit))
                createRequested = true;
            if (Editor::project.lua && ui.button({x + w - 124, ui.height - createOffset, 62, 24}, "+ UI", false, edit))
                createUIRequested = true;
            const auto available = prepare(doc, object);
            const int count = available.counts[Group::All];
            int rows = std::max(1, (ui.height - listTop - 150) / 30);
            int itemsTop = listTop + 34;
            if (count && (group_ == Group::All || choosingSection_) && filter_.empty()) {
                section.frame(ui, groups(ui, available, x, itemsTop, w, rows));
                return true;
            }
            if (group_ == Group::Project && filter_.empty() && count > rows && rows > 1) {
                projectShortcuts(ui, x, itemsTop, w);
                itemsTop += 30;
                --rows;
            }
            section.frame(ui, page(ui, x, itemsTop, w, count, rows, 114));
            if (!count)
                ui.text({x, itemsTop, w, 24}, "No matching components", Palette::muted);
            int index = 0;
            for (std::size_t i = 0; i < choices_.size(); ++i) {
                const auto check = candidates_[i].check;
                if (check == Check::Forbidden) continue;
                int row = index++ - first_;
                if (row < 0) continue;
                if (row >= rows) break;
                const auto& entry = choices_[i];
                auto label = entry.type;
                if (entry.type == "MeshRenderer") label += " / " + entry.fields.front().text->substr(7);
                if (check == Check::Duplicate) label += "  (added)";
                if (check == Check::MissingDependency)
                    label += "  (needs " + std::string(NetworkAuthoring::required(object, entry.type)) + ")";
                if (check == Check::SessionExists) label += "  (in scene)";
                Box item{x, itemsTop + row * 30, w, 27};
                const bool enabled = edit && check == Check::Available;
                const bool marked = megaDrive && w >= 176;
                const bool clicked = ui.button(item, marked ? std::string_view{} : std::string_view(label), false, enabled);
                if (marked) {
                    ui.text({x+6,item.y,w-72,item.h}, label, enabled ? Palette::text : Palette::disabled);
                    megaDrive->badge(ui, {x+w-65,item.y,64,item.h}, entry.type);
                }
                if (clicked) {
                    if (auto status = ComponentAttachment::apply(doc, *doc.edit.object(), entry); !status) {
                        attachmentError = status.error();
                        return true;
                    }
                    focus.clear();
                    reveal(object, entry.type);
                    break;
                }
            }
            return true;
        }
        ComponentGroups attached;
        projectGroups_.clearCounts();
        for (const auto& c : entries) {
            const auto group = ComponentGroups::of(c.type);
            attached.add(group);
            if (group == Group::Project && projectGroups_.enabled())
                projectGroups_.add(projectGroups_.section(c.type));
        }
        const bool canFilter = attached.distinct > 1 || projectGroups_.distinct > 1;
        if (!canFilter || !attached.counts[group_] || (section_ && !projectGroups_.counts[section_]) ||
            (choosingSection_ && !projectGroups_.distinct)) {
            if (group_ != Group::All || choosingSection_) selectGroup(Group::All);
            tab_ = Tab::Attached;
        }
        const int rows = std::max(1, (ui.height - listTop - 75) / 30);
        if (canFilter) {
            const bool choosing = tab_ == Tab::Filter;
            if (ui.button(title, {}, choosing)) {
                if (choosingSection_ && attached.distinct > 1) choosingSection_ = false;
                else {
                    tab_ = choosing ? Tab::Attached : Tab::Filter;
                    choosingSection_ = !choosing && attached.distinct == 1;
                }
                first_ = 0;
            }
            const auto label = choosingSection_ ? "< Project" : group_ == Group::All ? "Components" : groupName();
            ui.text({x + 6, title.y, title.w - 23, 24}, label);
            for (int i = 0; i < 4; ++i)
                ui.fill({x + title.w - 15 + i, title.y + 10 + i, 8 - 2 * i, 1}, Palette::text);
            if (tab_ == Tab::Filter) {
                section.frame(ui, groups(ui, attached, x, listTop, w, rows));
                return true;
            }
        } else header.caption(ui);
        if (entries.empty())
            ui.text({x, listTop, w, 24}, "No added components", Palette::muted);
        auto visible = [&](const Component& c) {
            return group_ == Group::All || (group_ == ComponentGroups::of(c.type) &&
                   (!section_ || section_ == projectGroups_.section(c.type)));
        };
        const Component* identity{};
        int extra{}, count = (section_ ? projectGroups_.counts[section_] : attached.counts[group_]) * 2;
        for (const auto& c : entries) {
            if (!visible(c)) continue;
            count += int(c.fields.size()) + int(hasMaterial(c));
            if (c.type == "NetworkIdentity") {
                identity = &c;
                extra = replicationRows(object, c);
                count += extra;
            }
        }
        section.frame(ui, page(ui, x, listTop, w, count, rows));
        int row = -first_;
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (row >= rows)
                break;
            if (!visible(*it)) continue;
            const bool network = identity == &*it;
            const bool material = hasMaterial(*it);
            const int end = std::min(rows, row + 2 + int(it->fields.size()) + int(material) + (network ? extra : 0));
            if (end > 0) {
                const int start = std::max(0, row);
                const bool link = edit && it->type.starts_with("UI/");
                ui.group(section.group(listTop + start * 30, (end - start) * 30 - 2),
                         row < 0 || link ? std::string_view{} : std::string_view(it->type), 75);
            }
            if (row >= 0) {
                int y = listTop + row * 30;
                if (edit && it->type.starts_with("UI/")) {
                    if (ui.button({x, y, w - 72, 25}, "View " + it->type)) previewRequested = it->type;
                } else if (!it->type.starts_with("Lua/") && !it->type.starts_with("UI/"))
                    referenceSource(ui, doc, {x, y, w - 74, 24}, it->type);
                const Box action{x + w - 69, y + 1, 68, 24};
                if (live) {
                    const bool canKeep = !it->fields.empty() && find(it->type) &&
                        InspectorField::component(it->type, it->fields.front().name).liveEditable();
                    if (ui.button(action, "Keep", false, canKeep)) keepRequested = it->type;
                } else if (it->type == "Camera3D" && !object.parts.legacyCamera &&
                           !doc.edit.scene().canDetachCamera(doc.edit.index)) {
                    section.required(ui, y);
                } else if (const auto dep = NetworkAuthoring::dependent(object, it->type); !dep.empty()) {
                    if (ui.button(action, "In use")) {
                        closeChoices();
                        attachmentError = "Remove " + std::string(dep) + " first";
                        return true;
                    }
                } else if (ui.button(action, "Remove")) {
                    closeChoices();
                    doc.store("Remove " + it->type);
                    NetworkAuthoring::detach(object, it->type);
                    entries.erase(it);
                    return true;
                }
            }
            ++row;
            if (material) {
                if (row >= 0 && row < rows)
                    materials.field(ui, x, listTop + row * 30, w, it->material, edit, it->type);
                ++row;
            }
            const auto* source = find(it->type);
            for (auto& field : it->fields) {
                if (network && field.name == "fields") continue;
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
                const bool reference = source && std::ranges::contains(source->objectReferences, field.name);
                if (!options && !reference) {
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
                auto beginChoice = [&] {
                    focus.clear();
                    openComponent_ = it->type;
                    openField_ = field.name;
                    objectId_ = doc.edit.object()->id;
                    page_ = doc.edit.page;
                    revision_ = doc.revision();
                    anchored_ = true;
                };
                if (reference) {
                    std::string_view type;
                    for (const auto& ref : source->componentReferences)
                        if (ref.field == field.name) {
                            type = ref.type;
                            break;
                        }
                    if (references_.field(ui, doc, {x, y, w, 24}, field.name, value,
                                          canChoose, expanded, draggedObject_, hiddenObject_, type)) {
                        if (!expanded) beginChoice();
                        else anchored_ = true;
                    }
                    continue;
                }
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
                    beginChoice();
                    chosen_ = -1;
                    for (const auto& option : source->choices) {
                        if (option.field != field.name) continue;
                        if (option.value == value) chosen_ = int(options_.size());
                        options_.push_back(&option);
                        labels_.push_back(option.label);
                    }
                    dropdown_.open(ui.absolute(box), std::max(0, chosen_));
                }
            }
            if (network &&
                ReplicationInspector::draw(ui, doc, *it, [&](auto type) { return find(type); },
                                           x, listTop, w, row, rows, edit, attachmentError)) {
                focus.clear();
                return true;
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
