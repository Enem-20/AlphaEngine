#pragma once
#include "EditorProject.hpp"
#include "SceneEdits.hpp"

#include "ComponentInspector.hpp"
#include "ScriptInspector.hpp"
#include <Alpha/Engine/Authoring/PropertyAccess.hpp>
#include <map>
#include <ranges>

namespace Editor {

class EditorFrame {
    using Component = Alpha::Engine::Levels::Component;
    using Property = Alpha::Engine::Levels::Property;
    using Query = Alpha::Engine::Authoring::PropertyAccess;
    struct Brush {
        float x{}, y{}, w{}, h{};
        int color{-1};
        bool enabled{true}, active{}, center{};
        char text[512]{};
    } brush_;
    struct Signal {
        int index{}, slot{};
        char type[128]{};
    } query_;
    Document& document_;
    ComponentInspector& components_;
    ScriptInspector& script_;
    Surface& ui_;
    PlaySession& play_;
    Runtime& runtime_;
    Window* window_;
    std::optional<Selection> copy_;
    std::string temporary_;
    bool modified_{};
    bool layoutHidesTabs_{};
    struct LegacyTabs {
        bool active{}, hidden{};
        Box previous{};
        int offset{};
    } legacyTabs_;
    // Old project preludes emit the tab row between reading and writing dockTab.
    // Use the actual spacing so narrow, scaled and custom-width tabs stay aligned.
    void placeLegacyTab(std::string_view op, Box& box) {
        auto& row = legacyTabs_;
        if (!row.active) return;
        const auto& prev = row.previous;
        if (op != "Button" || box.h != 24 ||
            (prev.h && (box.y != prev.y || std::abs(box.x - prev.x - prev.w - 2) > 1))) {
            row.active = false;
            return;
        }
        if (row.hidden) row.offset += box.x - prev.x;
        row.previous = box;
        box.x -= row.offset;
        const std::string_view text = brush_.text;
        row.hidden = hiddenDockTabs.contains(text) || (text == "Con" && hiddenDockTabs.console) ||
                     (text == "Out" && hiddenDockTabs.output) || (text == "Term" && hiddenDockTabs.terminal);
        if (row.hidden) box.w = 0;
    }
    Selection& current() { return copy_ ? *copy_ : document_.edit; }
    Selection& change(bool dirty) {
        modified_ |= dirty;
        if (!copy_)
            copy_ = document_.edit;
        return *copy_;
    }
    bool emit(std::string_view op) {
        if (drawing.items.size() >= 2048)
            return false;
        auto coord = [](float v) { return int(std::round(std::clamp(v, -65535.f, 65535.f))); };
        Box box{coord(brush_.x), coord(brush_.y), coord(brush_.w), coord(brush_.h)};
        placeLegacyTab(op, box);
        if (op == "Button" || op == "Label" || op == "Fill" || op == "Outline" || op == "Field" ||
            op == "Divider") {
            drawing.items.push_back({std::string(op), box, brush_.text, brush_.color, brush_.active,
                                     brush_.enabled, brush_.center});
            clicked = brush_.enabled && ui_.click(box);
            hovered = ui_.hover(box);
            rows = ui_.scroll(box);
        } else {
            if (op != "Hierarchy" && op != "Inspector" && op != "Scene" && op != "Project" &&
                op != "Console" && op != "Output" && op != "Terminal" && op != "Profiler" && op != "Debug" && op != "StatusBar" &&
                op != "Toolbar" && op != "History" && op != "MenuBar" && op != "CodeNavigation" && op != "DockArea")
                return false;
            if (drawing.panes.contains(op))
                return false;
            int right = std::clamp(box.x + box.w, 0, ui_.width),
                bottom = std::clamp(box.y + box.h, 0, ui_.height);
            box.x = std::clamp(box.x, 0, right);
            box.y = std::clamp(box.y, 0, bottom);
            box.w = right - box.x;
            box.h = bottom - box.y;
            drawing.panes.emplace(std::string(op), box);
            if (op == "Scene")
                drawing.sceneHeader = brush_.enabled;
        }
        return true;
    }
    bool builtIn(Object& obj, std::string_view type, const char* key, Query q) {
        const std::string_view field = key;
        if (field == "material" && Authoring::SceneSchema::renderer(type)) return q.access(obj, key);
        const char* selected = nullptr;
        int count{};
        Object::DocumentForm::visit(obj, type, [&](const char* name, const auto&, auto) {
            ++count;
            if (field == name || (field == "fieldName" && count == query_.slot)) selected = name;
        });
        if (field == "fieldCount") return q.number(count);
        if (!selected) return false;
        if (field == "fieldName") return q.string(selected);
        if (field != "shape") return q.access(obj, selected);
        if (q.write && (!q.text || (q.input() != "Cube" && q.input() != "Pyramid"))) return false;
        if (q.write) obj.parts.shape = q.input();
        return q.write || q.string(obj.parts.shape);
    }
    bool object(unsigned index, std::string_view type, const char* key, Query q) {
        if (index >= current().scene().objects.size() || (q.write && play_.playing()))
            return false;
        if (q.write && documentLocked)
            return true;
        if (type == "Object") {
            const std::string_view name = key;
            auto& scene = current().scene();
            const auto& obj = scene.objects[index];
            if (name == "id")
                return q.number(obj.id);
            if (name == "parent") {
                if (!q.write)
                    return q.number(scene.indexOf(obj.parent) + 1);
                if (!q.index(int(scene.objects.size()), 0))
                    return false;
                if (!scene.canParent(int(index), int(q.value) - 1))
                    return false;
                label = "Reparent " + obj.name;
                return change(true).scene().reparent(int(index), int(q.value) - 1);
            }
            if (name == "childCount" || name == "childAt") {
                int count = 0;
                for (int i = 0; i < int(scene.objects.size()); ++i) {
                    if (scene.objects[i].parent != obj.id)
                        continue;
                    if (++count == query_.slot && name == "childAt")
                        return q.number(i + 1);
                }
                return q.number(name == "childAt" ? 0 : count);
            }
        }
        auto& obj = (q.write ? change(true) : current()).scene().objects[index];
        if (type == "Object") {
            if (std::string_view(key) == "role") {
                if (!q.write) return q.string(obj.legacyRole());
                return obj.builtIn("Primitive3D") && builtIn(obj, "Primitive3D", "shape", q);
            }
            if (std::string_view(key) == "componentCount")
                return q.number(obj.components.size() + 1 + obj.renderable());
            if (std::string_view(key) == "componentType" && query_.slot > 0) {
                const auto slot = unsigned(query_.slot - 1);
                if (slot < obj.components.size()) return q.string(obj.components[slot].type);
                if (slot == obj.components.size()) return q.string(obj.transformType());
                if (slot == obj.components.size() + 1 && obj.renderable()) return q.string(obj.rendererName());
                return false;
            }
            if (play_.playing() && !q.write) {
                if (auto* live = play_.object(runtime_, index)) {
                    const auto& transform = live->transform();
                    const float scale = obj.spatial() ? 100.f : 1.f;
                    const std::string_view name = key;
                    if (name == "x")
                        return q.number(transform.position.x * scale);
                    if (name == "y")
                        return q.number(transform.position.y * scale);
                    if (name == "z")
                        return q.number(transform.position.z * scale);
                    if (name == "rx")
                        return q.number(transform.rotation.x);
                    if (name == "ry")
                        return q.number(transform.rotation.y);
                    if (name == "rz")
                        return q.number(transform.rotation.z);
                }
            }
            return q.access(obj, key);
        }
        if (!type.starts_with("C:"))
            return false;
        if (obj.builtIn(type.substr(2))) return builtIn(obj, type.substr(2), key, q);
        auto it = std::ranges::find(obj.components, type.substr(2), &Component::type);
        if (it == obj.components.end())
            return false;
        if (std::string_view(key) == "material" && (it->type.starts_with("UI/") || Authoring::SceneSchema::renderer(it->type)))
            return q.access(*it, key);
        if (std::string_view(key) == "fieldCount")
            return q.number(it->fields.size());
        if (std::string_view(key) == "fieldName" && query_.slot > 0 &&
            unsigned(query_.slot) <= it->fields.size())
            return q.string(it->fields[query_.slot - 1].name);
        auto field = std::ranges::find(it->fields, std::string_view(key), &Property::name);
        if (field == it->fields.end()) return false;
        if (field->text) {
            if (!q.text) return false;
            if (!q.write) return q.string(*field->text);
            if (q.input().contains('\0')) return false;
            field->text->assign(q.input());
            return true;
        }
        if (q.text)
            return false;
        if (q.write)
            field->value = q.value;
        else {
            auto* live = play_.playing() ? play_.object(runtime_, index) : nullptr;
            return q.number(live ? document_.catalog->current(live, *it, *field) : field->value);
        }
        return true;
    }
    bool componentChange(std::string_view type, bool add, std::string_view model = {}) {
        if (documentLocked)
            return true;
        if (play_.playing() || query_.index < 1 || unsigned(query_.index) > current().scene().objects.size())
            return false;
        auto& obj = change(true).scene().objects[query_.index - 1];
        if (Authoring::SceneSchema::transform(type)) return add && obj.builtIn(type);
        if (Authoring::SceneSchema::renderer(type)) {
            if (obj.builtIn(type)) {
                if (!add) ComponentAttachment::detachRenderer(obj);
                return true;
            }
            if (type == "Primitive3D" && obj.extraPrimitive()) {
                if (!add) std::erase_if(obj.components, [](const auto& entry) { return entry.type == "Primitive3D"; });
                return true;
            }
            if (!add) return false;
            Component entry{std::string(type)};
            if (type == "MeshRenderer") entry.fields.push_back({"model", 0, std::string(model)});
            return bool(ComponentAttachment::attach(document_, obj, entry, [] {}));
        }
        auto& list = obj.components;
        auto it = std::ranges::find(list, type, &Component::type);
        if (!add) {
            if (it == list.end())
                return false;
            if (!NetworkAuthoring::dependent(obj, type).empty()) return false;
            NetworkAuthoring::detach(obj, type);
            list.erase(it);
            return true;
        }
        if (it != list.end())
            return true;
        if (const auto* entry = components_.find(type))
            list.push_back(entry->value);
        else if (type.starts_with("UI/") || type.starts_with("Lua/"))
            list.push_back({std::string(type), {}});
        else
            return false;
        return true;
    }
    bool state(std::string_view key, Query q) {
        auto& e = current();
        if (key == "terminalToggle" && !q.write)
            return q.number(terminalToggle, true);
        if (key == "hideConsole" && !q.write) {
            layoutHidesTabs_ = true;
            legacyTabs_.active = false;
            return q.number(hiddenDockTabs.console, true);
        }
        if (key == "hideOutput" && !q.write) return q.number(hiddenDockTabs.output, true);
        if (key == "hideTerminal" && !q.write) return q.number(hiddenDockTabs.terminal, true);
        if (key == "dockTab") {
            if (!q.write) {
                legacyTabs_ = {.active = !layoutHidesTabs_ &&
                    (hiddenDockTabs.console || hiddenDockTabs.output || hiddenDockTabs.terminal)};
                return q.string(dockTab);
            }
            legacyTabs_.active = false;
            if (!q.text || q.input().size() > 64) return false;
            drawing.dockTab = q.input();
            // Existing projects can still be running an Editor.lua without dockTitle.
            // Only consider the row of tab buttons immediately preceding this selection.
            if (drawing.dockTitles.empty() && !drawing.items.empty()) {
                const auto row = drawing.items.back().box;
                for (auto& item : drawing.items | std::views::reverse) {
                    if (item.kind != "Button" || item.box.y != row.y || item.box.h != row.h) break;
                    auto title = [&](const char* name, bool hidden) {
                        if (hidden) item.kind.clear();
                        else drawing.dockTitles[name] = item.box;
                    };
                    if (item.text == "Console" || item.text == "Con") title("Console", hiddenDockTabs.console);
                    if (item.text == "Output" || item.text == "Out") title("Output", hiddenDockTabs.output);
                    if (item.text == "Terminal" || item.text == "Term") title("Terminal", hiddenDockTabs.terminal);
                }
            }
            return true;
        }
        if (key == "dockRequested" && !q.write)
            return q.number(dockRequested, true);
        if (key == "dockTitle" && q.write && q.text && q.input().size() <= 64) {
            if (drawing.items.empty() || drawing.items.back().kind != "Button") return false;
            if (hiddenDockTabs.contains(q.input())) {
                legacyTabs_.hidden = true;
                drawing.items.back().kind.clear();
                return true;
            }
            // The title may be localized or abbreviated. Keep the pane identity with its hit target.
            drawing.dockTitles.insert_or_assign(std::string(q.input()), drawing.items.back().box);
            return true;
        }
        if (key == "terminalDock" && q.write && !q.text && q.boolean && *q.boolean) {
            drawing.terminalDock = q.value != 0;
            return true;
        }
        if (key == "retain" && q.write && !q.text && q.boolean && *q.boolean) {
            retain = q.value != 0;
            return true;
        }
        if (key == "selection") {
            if (!q.write)
                return q.number(e.index + 1);
            if (documentLocked)
                return true;
            if (!q.index(int(e.scene().objects.size()), 0))
                return false;
            change(false).index = int(q.value) - 1;
            return true;
        }
        if (key == "scene") {
            if (!q.write)
                return q.number(e.page + 1);
            if (documentLocked)
                return true;
            if (play_.playing() || !q.index(int(e.data.scenes.size())))
                return false;
            auto& target = change(false);
            target.page = int(q.value) - 1;
            target.index = -1;
            return true;
        }
        if (key == "sceneName") {
            if (!q.write)
                return q.string(e.scene().name);
            if (documentLocked)
                return true;
            if (play_.playing() || !q.text)
                return false;
            change(true).scene().name = q.input();
            return true;
        }
        if (key == "unitAlias" || key == "unitScale" || key == "canvasWidth" || key == "canvasHeight") {
            if (q.write && documentLocked)
                return true;
            if (q.write && play_.playing())
                return false;
            return q.access((q.write ? change(true) : current()).scene(), key.data());
        }
        if (key == "sceneCount")
            return q.number(e.data.scenes.size());
        if (key == "sceneAt" && query_.slot > 0 && unsigned(query_.slot) <= e.data.scenes.size())
            return q.string(e.data.scenes[query_.slot - 1].name);
        if (key == "count")
            return q.number(e.scene().objects.size());
        if (key == "spatial")
            return q.number(e.scene().spatial(), true);
        if (key == "playing")
            return q.number(play_.playing(), true);
        if (key == "paused")
            return q.number(play_.paused, true);
        if (key == "frame")
            return q.number(play_.frames);
        if (key == "modified")
            return q.number(document_.dirty || modified_, true);
        if (key == "project")
            return q.string(Editor::project.name.c_str());
        if (key == "width")
            return q.number(ui_.width);
        if (key == "height")
            return q.number(ui_.height);
        if (key == "mouseX")
            return q.number(ui_.mouse.x);
        if (key == "mouseY")
            return q.number(ui_.mouse.y);
        if (key == "pressed")
            return q.number(ui_.mouse.pressed && ui_.mouse.inside, true);
        if (key == "down")
            return q.number(ui_.mouse.down, true);
        if (key == "wheel")
            return q.number(ui_.gestures.wheel);
        if (key == "fileCount" || key == "fileAt") {
            const auto& files = script_.files();
            drawing.reads.files = script_.filesRevision();
            if (key == "fileCount") return q.number(files.size());
            if (query_.slot <= 0 || unsigned(query_.slot) > files.size()) return false;
            temporary_ = files[query_.slot - 1].lexically_relative(Editor::project.root).generic_string();
            return q.string(temporary_);
        }
        if (key == "file") {
            drawing.reads.path = script_.document().path;
            temporary_ = script_.document().path.lexically_relative(Editor::project.root).generic_string();
            return q.string(temporary_);
        }
        if (key == "replaceCode" && q.write && q.text && !q.input().contains('\0') && !play_.playing() &&
            script_.active && requests.size() < 64) {
            requests.emplace_back("replaceCode", q.input());
            return true;
        }
        if (key == "code") {
            drawing.reads.document(script_.document());
            return q.string(script_.document().text);
        }
        if (key == "unsaved") {
            drawing.reads.unsaved = script_.dirty();
            return q.number(*drawing.reads.unsaved, true);
        }
        if (key == "editing")
            return q.number(script_.active, true);
        if (key == "wide")
            return q.number(script_.wide, true);
        if (key == "focus" || key == "draft") {
            std::string& target = key == "focus" ? focus : draft;
            if (!q.write)
                return q.string(target);
            if (!q.text || q.input().size() > 512 || q.input().contains('\0'))
                return false;
            target = q.input();
            return true;
        }
        if (key == "submitted")
            return q.string(submitted);
        if (key == "answer")
            return q.string(answer);
        if (key == "message")
            return q.string(message);
        if (key == "clicked")
            return q.number(clicked, true);
        if (key == "hovered")
            return q.number(hovered, true);
        if (key == "rows")
            return q.number(rows);
        if (key == "historySize" || key == "head" || key == "historyId" || key == "parentId" ||
            key == "revision" || key == "savedId") {
            auto query = [&](const auto& h) {
                if (key == "head")
                    return q.number(h.head());
                if (key == "savedId")
                    return q.number(h.saved());
                if (key == "historySize")
                    return q.number(h.size());
                int i = 0;
                bool found = false;
                h.each([&](auto id, auto parent, const auto& label, auto, auto) {
                    if (++i == query_.slot)
                        found =
                            key == "revision" ? q.string(label) : q.number(key == "historyId" ? id : parent);
                });
                return found;
            };
            if (std::string_view(query_.type) != "Code") return query(document_.history());
            drawing.reads.document(script_.document());
            return query(script_.document().history());
        }
        if (key == "checkout" && !play_.playing() && q.index(2147483647) && requests.size() < 64) {
            requests.emplace_back(std::string_view(query_.type) == "Code" ? "codeHistory" : "sceneHistory",
                                  std::to_string(int(q.value)));
            return true;
        }
        if (key == "label" && q.write && q.text) {
            label = q.input();
            return true;
        }
        if (key == "typeCount")
            return q.number(components_.available().size());
        if (key == "typeAt" && query_.slot > 0 && unsigned(query_.slot) <= components_.available().size())
            return q.string(components_.available()[query_.slot - 1].type);
        if (key == "keyPressed" || key == "keyDown") {
            auto code = Alpha::Engine::keyFromName(query_.type);
            return q.number(
                window_ && code != Alpha::Engine::Key::Unknown &&
                    (key == "keyPressed" ? window_->isKeyPressed(code) : window_->isKeyDown(code)),
                true);
        }
        if (key == "newObject" && q.write && q.text && !play_.playing()) {
            if (documentLocked)
                return true;
            label = "New object";
            auto& next = change(true);
            auto& s = next.scene();
            next.index = int(s.objects.size());
            s.append(SceneEdits::defaultObject(s, next.index));
            if (!q.input().empty())
                s.objects.back().name = q.input();
            return true;
        }
        if (q.write && q.text && !q.input().contains('\0')) {
            if (key == "emit")
                return emit(q.input());
            if (key == "addMesh") return componentChange("MeshRenderer", true, q.input());
            if (key == "add" || key == "remove")
                return componentChange(q.input(), key == "add");
            if ((key == "command" || key == "open" || key == "log") && requests.size() < 64) {
                requests.emplace_back(key, q.input());
                return true;
            }
        }
        if (key == "slot" || key == "index" || key == "type")
            return q.access(query_, key.data());
        if (q.write && (key == "error" || key == "building"))
            return false;
        return q.access(flags, key.data());
    }

  public:
    static constexpr unsigned base = 65536;
    struct Camera {
        float x{}, y{}, z{}, rx{}, ry{}, rz{}, zoom{1}, distance{6};
    } camera;
    bool placeCamera{};
    struct Flags {
        bool grid{}, snap{}, building{}, error{}, dragging{}, preview{true};
    } flags;
    struct HiddenDockTabs {
        bool console{}, output{}, terminal{};
        bool contains(std::string_view name) const {
            return (name == "Console" && console) || (name == "Output" && output) ||
                   (name == "Terminal" && terminal);
        }
        bool operator==(const HiddenDockTabs&) const = default;
    } hiddenDockTabs;
    struct LayoutKey {
        int w, h, scene, selection;
        unsigned revision;
        bool code, wide, grid, snap, building, playing;
        HiddenDockTabs hiddenDockTabs;
        bool operator==(const LayoutKey&) const = default;
    };
    std::optional<LayoutKey> cacheKey() const {
        if (play_.playing() || ui_.mouse.pressed || ui_.mouse.released || ui_.mouse.down ||
            ui_.gestures.wheel || terminalToggle || dockRequested || !focus.empty() || !submitted.empty())
            return {};
        return LayoutKey{ui_.width,
                         ui_.height,
                         document_.edit.page,
                         document_.edit.index,
                         document_.history().head(),
                         script_.active,
                         script_.wide,
                         flags.grid,
                         flags.snap,
                         flags.building,
                         play_.playing(),
                         hiddenDockTabs};
    }
    struct Item {
        std::string kind;
        Box box;
        std::string text;
        int color;
        bool active, enabled, center;
    };
    // Only properties actually read while painting a retained layout can invalidate it.
    struct CodeReads {
        struct Revision {
            unsigned head, saved, size;
        };
        std::optional<Revision> source;
        std::optional<std::filesystem::path> path;
        std::optional<unsigned> files;
        std::optional<bool> unsaved;
        void document(const CodeDocument& doc) {
            if (source) return;
            path = doc.path;
            const auto& history = doc.history();
            source.emplace(history.head(), history.saved(), history.size());
        }
        bool matches(const ScriptInspector& script) const {
            if (unsaved && *unsaved != script.dirty()) return false;
            if (files && *files != script.filesRevision()) return false;
            if (path && *path != script.document().path) return false;
            if (!source) return true;
            const auto& history = script.document().history();
            return source->head == history.head() &&
                   source->saved == history.saved() && source->size == history.size();
        }
    };
    struct Drawing {
        CodeReads reads;
        std::vector<Item> items;
        std::map<std::string, Box, std::less<>> panes;
        std::map<std::string, Box, std::less<>> dockTitles;
        bool sceneHeader{true};
        bool terminalDock{};
        std::string dockTab;
        std::optional<int> menuLimit;

        // Reuse the available toolbar space with the rest of a retained layout.
        int spaceAfterMenu(Box menu, int width) {
            if (!menu.w) return 0;
            if (menuLimit) return *menuLimit;
            const int left = menu.x + menu.w;
            int right = width;
            auto reserve = [&](Box b) {
                if (b.y < menu.y + menu.h && b.y + b.h > menu.y && b.x + b.w > left)
                    right = std::min(right, b.x);
            };
            for (auto& [name, pane] : panes) reserve(pane);
            for (auto& item : items) {
                if (item.kind == "Fill" && item.box.contains(menu.x, menu.y)) continue;
                reserve(item.box);
            }
            menuLimit = std::max(0, right - left);
            return *menuLimit;
        }
    } drawing;
    bool accepts(const Drawing& cached) const { return cached.reads.matches(script_); }
    bool retain{};
    bool terminalToggle{}, documentLocked{};
    std::string_view dockTab;
    bool dockRequested{};
    std::vector<std::pair<std::string, std::string>> requests;
    std::string focus, draft, label{"Lua edit"};
    std::string_view message, submitted, answer;
    bool clicked{}, hovered{};
    int rows{};
    EditorFrame(Document& doc, ComponentInspector& components, ScriptInspector& script, Surface& ui,
                PlaySession& play, Runtime& runtime, Window* window)
        : document_(doc), components_(components), script_(script), ui_(ui), play_(play), runtime_(runtime),
          window_(window) {}
    const auto& scenes() const { return document_.edit.data.scenes; }
    const auto& objects() const { return document_.edit.scene().objects; }
    const auto& componentTypes() const { return components_.available(); }
    Box pane(std::string_view name) const {
        auto it = drawing.panes.find(name);
        return it == drawing.panes.end() ? Box{} : it->second;
    }
    bool contains(unsigned id, const char* type) {
        if (id == base)
            return !type || !std::strcmp(type, "Editor") || !std::strcmp(type, "Brush") ||
                   !std::strcmp(type, "Camera");
        auto index = id - base - 1;
        if (index >= current().scene().objects.size())
            return false;
        if (!type || !std::strcmp(type, "Object"))
            return true;
        const auto& obj = current().scene().objects[index];
        std::string_view name = type;
        return name.starts_with("C:") && (obj.builtIn(name.substr(2)) ||
               std::ranges::find(obj.components, name.substr(2), &Component::type) != obj.components.end());
    }
    bool field(unsigned id, const char* type, const char* key, double& value, bool write, bool* boolean,
               const char** text, std::size_t* length) {
        Query q{value, write, boolean, text, length};
        if (!key || !type)
            return false;
        if (id != base)
            return object(id - base - 1, type, key, q);
        if (!std::strcmp(type, "Camera")) {
            if (q.write && (play_.playing() || q.text || std::abs(q.value) > 100000))
                return false;
            placeCamera |= q.write;
            return q.access(camera, key);
        }
        if (!std::strcmp(type, "Brush"))
            return q.access(brush_, key);
        return !std::strcmp(type, "Editor") && state(key, q);
    }
    Status commit(auto&& selected) {
        if (!copy_)
            return {};
        if (modified_) {
            for (unsigned i = 0; i < copy_->data.scenes.size(); ++i) {
                if (auto result = copy_->data.scenes[i].propagate(document_.edit.data.scenes[i]); !result)
                    return result;
            }
            if (auto result = copy_->data.validate(validator(document_.catalog)); !result)
                return result;
            for (const auto& scene : copy_->data.scenes)
                if (auto result = NetworkAuthoring::validate(scene); !result) return result;
            document_.store(std::move(label));
        }
        bool changed = copy_->page != document_.edit.page || copy_->index != document_.edit.index;
        document_.edit = std::move(*copy_);
        if (changed)
            selected(document_.edit.index);
        return {};
    }
};
}
