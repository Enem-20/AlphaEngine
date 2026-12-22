#pragma once

#include "SceneView.hpp"
#include "TransformTool.hpp"
#include "AssetPreview.hpp"
#include "ScriptInspector.hpp"
#include "DialoguePreview.hpp"
#include "DialogueGraph.hpp"
#include "Build.hpp"
#include "PanelLayout.hpp"
#include "ComponentInspector.hpp"
#include "Creator.hpp"
#include "EditorStyle.hpp"
#include "HistoryPanel.hpp"
#include "Commands.hpp"
#include "ObjectTree.hpp"
#include "FileTree.hpp"
#include "Origin.hpp"
#include <set>

namespace Editor {

class Workspace {
    Runtime& runtime_;
    Document document_;
    PlayModules& modules_;
    PlaySession play_;
    Surface ui_;
    SceneView sceneView_;
    TransformTool transform_;
    AssetDrop drop_;
    AssetPreview asset_;
    PreviewTiles tiles_;
    std::filesystem::path pendingPreview_;
    SceneMouse sceneMouse_;
    CanvasCamera canvas_;
    Navigation navigation_;
    void resetView() {
        transform_.cancel();
        sceneMouse_.cancel();
        navigation_ = {};
        canvas_ = {};
        sceneView_.reset();
    }
    ScriptInspector script_;
    DialoguePreview dialogue_;
    DialogueGraph graph_;
    Output output_;
    StreamCapture standard_, errors_;
    Build build_{output_};
    TextInput input_;
    ConsolePanel console_{output_};
    Commands commands_{output_, console_};
    std::string pendingCommand_, styleError_, previewError_, scriptInfo_;
    bool outputTab_{};
    Creator creator_;
    EditorStyle style_;
    HistoryPanel history_;
    void restoreHistory() {
        asset_.close();
        tree_.reset();
        refreshAt_ = {};
        field_.clear();
        dragging_ = false;
        components_.reset();
        creator_.active = false;
        resetView();
    }
    bool previewEnabled_{true};
    std::string customFocus_, submitted_, answer_;
    ScenePreview preview_;
    bool previewFailed_{}, styled_{};
    unsigned materialVersion_{};
    const Material* previewSurface(std::string_view path) {
        if (path.empty() || previewFailed_ || build_.running())
            return nullptr;
        styled_ = true;
        Material value;
        value.source = path;
        return runtime_.draw().style(std::move(value));
    }
    std::chrono::steady_clock::time_point refreshAt_{};
    std::string pendingType_, pendingObject_, pendingScene_;
    bool testing_{}, playAfterBuild_{}, focusRequested_{};
    int savedPage_{}, savedIndex_{};
    void restoreSelection() {
        document_.edit.page = savedPage_;
        select(savedIndex_);
    }
    std::string message_{"Ready"}, field_, draft_;
    int offset_{};
    ObjectTree tree_;
    FileTree files_;
    std::string originAsset_;
    std::vector<int> movingBranch_;
    bool error_{}, grid_{true}, snap_{}, dragging_{};
    float dx_{}, dy_{};
    PanelLayout panels_;
    ComponentInspector components_;
    Box view_{};
    float scale_{};
    static constexpr unsigned panel = 0x383838, border = 0x1b1b1b, dim = 0xaaaaaa, blue = 0x467dae;

    void report(Status status, std::string text) {
        error_ = !status;
        message_ = status ? std::move(text) : std::move(status).error();
        output_.post(Output::Editor, message_, error_ ? Output::Error : Output::Info);
    }
    void select(int index) {
        asset_.close();
        transform_.cancel();
        originAsset_.clear();
        creator_.active = false;
        script_.hide();
        components_.reset();
        document_.edit.index = index;
        field_.clear();
        dragging_ = false;
    }
    void stop() {
        auto result = play_.stop(runtime_);
        restoreSelection();
        ui_.reset();
        report(std::move(result), "Stopped");
    }
    bool scriptsChanged() const {
        namespace fs = std::filesystem;
        std::set<std::string_view> checked;
        for (const auto& scene : document_.edit.data.scenes)
            for (const auto& obj : scene.objects)
                for (const auto& component : obj.components) {
                    if (!component.type.starts_with("Lua/") || !checked.insert(component.type).second)
                        continue;
                    const auto path = component.type.substr(4);
                    auto source = readDocumentFile(fs::path(ALPHA_PROJECT_ROOT) / "src/scripts/lua" / path);
                    auto asset = readDocumentFile(fs::path(ALPHA_EDITOR_BUILD) / "bin/assets" / path);
                    if (!source || !asset || *asset != *source)
                        return true;
                }
        return false;
    }
    void togglePlay(bool assetsReady = false) {
        asset_.close();
        if (play_.playing()) {
            stop();
            return;
        }
        if (build_.running())
            return;
        if (script_.active && script_.dirty()) {
            report(fail("Save script changes before Play"), {});
            return;
        }
        if (!assetsReady && scriptsChanged()) {
            auto status = build_.start();
            playAfterBuild_ = bool(status);
            report(std::move(status), "Updating Lua scripts before Play");
            return;
        }
        sceneMouse_.cancel();
        savedPage_ = document_.edit.page;
        savedIndex_ = document_.edit.index;
        select(savedIndex_);
        auto result = play_.play(runtime_, document_.edit);
        if (!result && play_.playing())
            stop();
        report(std::move(result), "Playing");
    }
    void addObject(bool child = false) {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        const int parent = child ? edit.index : -1;
        auto obj = EditorFrame::defaultObject(scene.spatial(), int(scene.objects.size()));
        if (parent >= 0) {
            auto& anchor = scene.objects[parent];
            obj.x = std::clamp(anchor.x + (scene.spatial() ? 100 : 24), scene.spatial() ? -100000 : 0,
                               scene.spatial() ? 100000 : 320);
            obj.y = anchor.y;
            obj.z = anchor.z;
        }
        document_.store(child ? "New child" : "New object");
        select(scene.append(std::move(obj), parent));
    }
    void reparent(int child, int parent) {
        auto& scene = document_.edit.scene();
        if (!scene.canParent(child, parent)) {
            report(fail("Cannot parent an object to itself or its descendant"), {});
            return;
        }
        auto& obj = scene.objects[child];
        if (obj.parent == (parent < 0 ? 0 : scene.objects[parent].id))
            return;
        auto next = document_.edit.data;
        next.scenes[document_.edit.page].reparent(child, parent);
        if (auto status = next.validate(document_.catalog); !status) {
            report(std::move(status), {});
            return;
        }
        document_.store((parent < 0 ? "Unparent " : "Reparent ") + obj.name);
        scene.reparent(child, parent);
        select(child);
    }
    void eraseObject() {
        if (!document_.edit.object() || !document_.edit.scene().canErase(document_.edit.index))
            return;
        document_.store("Delete " + document_.edit.object()->name);
        document_.edit.scene().erase(document_.edit.index);
        select(-1);
    }

    void commit() {
        if (field_.empty())
            return;
        if (field_.starts_with("Sprite ")) {
            auto status = asset_.sprites.edit(std::string_view(field_).substr(7),draft_);
            field_.clear();
            report(std::move(status), "Updated sprite");
            return;
        }
        if (field_ == "LuaField") {
            submitted_ = std::exchange(customFocus_, {});
            answer_ = draft_;
            field_.clear();
            return;
        }
        if (field_ == "File") {
            creator_.name = draft_;
            field_.clear();
            return;
        }
        if (field_ == "Search") {
            components_.search(draft_);
            field_.clear();
            return;
        }
        auto edit = document_.edit;
        if (field_ == "Scene")
            edit.scene().name = draft_;
        else if (auto* o = edit.object()) {
            if (field_ == "Name")
                o->name = draft_;
            else if (field_ == "Color")
                o->color = draft_;
            else if (o->spatial() && (field_.starts_with("Scale ") || field_ == "Unit size" ||
                     field_ == "X" || field_ == "Y" || field_ == "Z" ||
                     field_ == "Width" || field_ == "Height" || field_ == "Depth")) {
                double n{};
                std::ranges::replace(draft_, ',', '.');
                auto end = draft_.data() + draft_.size();
                auto parsed = std::from_chars(draft_.data(), end, n);
                if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(n)) {
                    field_.clear();
                    report(fail("Expected a number"), {});
                    return;
                }
                if (field_ == "Unit size")
                    edit.scene().unitScale = n;
                else if (field_.starts_with("Scale ")) {
                    auto& axis = field_ == "Scale X" ? o->scaleX : field_ == "Scale Y" ? o->scaleY : o->scaleZ;
                    axis = n >= .0001 && n <= 10000 ? float(n) : 0.f;
                } else {
                    auto& axis = field_ == "X" ? o->x : field_ == "Y" ? o->y : field_ == "Z" ? o->z :
                                 field_ == "Width" ? o->width : field_ == "Height" ? o->height : o->depth;
                    if (!edit.scene().stored(n, axis)) {
                        field_.clear();
                        report(fail("Value outside scene range"), {});
                        return;
                    }
                }
            } else if (field_.contains('.')) {
                if (auto status = ComponentInspector::change(*o, field_, draft_); !status) {
                    report(std::move(status), {});
                    field_.clear();
                    return;
                }
            } else {
                int number{};
                const auto end = draft_.data() + draft_.size();
                auto parse = std::from_chars(draft_.data(), end, number);
                if (parse.ec != std::errc{} || parse.ptr != end) {
                    report(fail("Expected an integer"), {});
                    field_.clear();
                    return;
                }
                if (field_ == "X")
                    o->x = number;
                if (field_ == "Y")
                    o->y = number;
                if (field_ == "Width")
                    o->width = number;
                if (field_ == "Height")
                    o->height = number;
                if (field_ == "Z")
                    o->z = number;
                if (field_ == "Rot X")
                    o->rx = number;
                if (field_ == "Rot Y")
                    o->ry = number;
                if (field_ == "Rot Z")
                    o->rz = number;
                if (field_ == "Depth")
                    o->depth = number;
                if (field_ == "FOV")
                    o->width = number;
                if (field_ == "Priority")
                    o->setCameraPriority(number);
            }
        }
        auto title = std::exchange(field_, {});
        auto valid = edit.scene().propagate(document_.edit.scene());
        if (valid)
            valid = edit.data.validate(document_.catalog);
        if (valid) {
            document_.store("Edit " + title);
            document_.edit = std::move(edit);
        }
        report(std::move(valid), "Modified");
    }

    void keyboard(Window w) {
        auto pressed = [&](int key) { return w.isKeyPressed(key); };
        bool ctrl = w.isKeyDown(224) || w.isKeyDown(228);
        if (!field_.empty()) {
            if (pressed(41)) {
                if (field_ == "Search")
                    components_.reset();
                if (field_ == "LuaField")
                    customFocus_.clear();
                field_.clear();
                return;
            }
            if (pressed(42) && !draft_.empty()) {
                auto end = draft_.size() - 1;
                while (end && (static_cast<unsigned char>(draft_[end]) & 192) == 128)
                    --end;
                draft_.resize(end);
            }
            bool shift = w.isKeyDown(225) || w.isKeyDown(229);
            if (ctrl && pressed(4))
                draft_.clear();
            if (!ctrl && draft_.size() < 31) {
                for (int k = 4; k < 30; ++k)
                    if (pressed(k))
                        draft_ += char((shift ? 'A' : 'a') + k - 4);
                for (int k = 30; k < 40; ++k)
                    if (pressed(k))
                        draft_ += shift && k == 32 ? '#' : char('0' + (k - 29) % 10);
                if (pressed(44))
                    draft_ += ' ';
                if (pressed(45))
                    draft_ += shift ? '_' : '-';
                if (pressed(55) || pressed(99))
                    draft_ += '.';
            }
            if (pressed(40) || ui_.mouse.pressed || (ctrl && pressed(22)))
                commit();
            if (!ctrl)
                return;
        }
        if (asset_.active() && !play_.playing()) {
            if (pressed(SDL_SCANCODE_ESCAPE) || (ctrl && pressed(SDL_SCANCODE_W))) asset_.close();
            else if (ctrl && pressed(SDL_SCANCODE_P)) togglePlay();
            else if (ctrl && pressed(SDL_SCANCODE_S) && asset_.slicing()) saveSprite(false);
            else if (ctrl && asset_.slicing() && (pressed(SDL_SCANCODE_Z) || pressed(SDL_SCANCODE_Y)))
                asset_.sprites.undo(pressed(SDL_SCANCODE_Y) || w.isKeyDown(SDL_SCANCODE_LSHIFT) || w.isKeyDown(SDL_SCANCODE_RSHIFT));
            else if (!ctrl && pressed(SDL_SCANCODE_F)) asset_.reset();
            else if (!ctrl && asset_.slicing()) {
                for (auto key : {SDL_SCANCODE_SPACE,SDL_SCANCODE_LEFT,SDL_SCANCODE_RIGHT,SDL_SCANCODE_DELETE})
                    if (pressed(key)) asset_.sprites.shortcut(key);
            }
            return;
        }
        if (ctrl && pressed(19))
            togglePlay();
        else if (play_.playing()) {
            if (pressed(41))
                stop();
            if (ctrl && pressed(47))
                play_.paused = !play_.paused;
            if (ctrl && pressed(48))
                play_.paused = play_.step = true;
        } else if (ctrl && pressed(SDL_SCANCODE_TAB)) {
            creator_.active = false;
            script_.cycle(w.isKeyDown(SDL_SCANCODE_LSHIFT) || w.isKeyDown(SDL_SCANCODE_RSHIFT));
        } else if (ctrl && pressed(SDL_SCANCODE_S)) {
            if (w.isKeyDown(SDL_SCANCODE_LSHIFT) || w.isKeyDown(SDL_SCANCODE_RSHIFT)) save();
            else report(document_.save(), "Saved assets/scenes.json");
        } else if (ctrl && pressed(SDL_SCANCODE_D)) duplicate();
        else if (ctrl && pressed(SDL_SCANCODE_B) && !build_.running()) build();
        else if (pressed(SDL_SCANCODE_F2) && document_.edit.object()) {
            draft_=document_.edit.object()->name;
            field_="Name";
        } else if (pressed(SDL_SCANCODE_ESCAPE)) {
            creator_.active=false;
            select(-1);
        } else if (!ctrl && (pressed(SDL_SCANCODE_UP) || pressed(SDL_SCANCODE_DOWN) ||
                             pressed(SDL_SCANCODE_LEFT) || pressed(SDL_SCANCODE_RIGHT))) {
            int key = pressed(SDL_SCANCODE_UP) ? SDL_SCANCODE_UP : pressed(SDL_SCANCODE_DOWN) ? SDL_SCANCODE_DOWN :
                      pressed(SDL_SCANCODE_LEFT) ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT;
            select(tree_.navigate(document_.edit,key));
        }
        else if (ctrl && (pressed(29) || pressed(28)))
            document_.undo(pressed(28) || w.isKeyDown(225) || w.isKeyDown(229));
        else if (!ctrl && (pressed(SDL_SCANCODE_W) || pressed(SDL_SCANCODE_E)))
            transform_.rotate(pressed(SDL_SCANCODE_E));
        else if (!ctrl && transform_.rotating() && document_.edit.scene().spatial() &&
                 (pressed(SDL_SCANCODE_X) || pressed(SDL_SCANCODE_Y) || pressed(SDL_SCANCODE_Z)))
            transform_.axis(pressed(SDL_SCANCODE_X) ? 1 : pressed(SDL_SCANCODE_Y) ? 2 : 3);
        else if (!ctrl && pressed(SDL_SCANCODE_F))
            navigation_.focus = true;
        else if (!ctrl && pressed(SDL_SCANCODE_HOME))
            navigation_.reset = true;
        else if (pressed(76))
            eraseObject();
    }

    void beginCreate() {
        asset_.close();
        script_.hide();
        if (script_.active) return;
        creator_.choose(Creator::Component);
        field_.clear();
    }
    void openSource(const std::filesystem::path& path, unsigned line = 0) {
        asset_.close();
        originAsset_.clear();
        creator_.active = false;
        field_.clear();
        script_.openSource(path, line);
        if (!script_.active || script_.document().path != path)
            report(fail(script_.info), {});
    }
    void openStyle() {
        std::error_code ec;
        if (!std::filesystem::exists(EditorStyle::path, ec) && !ec) {
            auto layout = readDocumentFile(EditorStyle::initial);
            if (!layout) {
                report(fail(layout.error()), {});
                return;
            }
            if (auto status = Creator::create(EditorStyle::path, *layout); !status) {
                report(std::move(status), {});
                return;
            }
        }
        style_.example = false;
        openSource(EditorStyle::path);
        refreshAt_ = {};
    }
    void attach(const Gameplay::Layout::Component& component) {
        auto* object = document_.edit.object();
        if (!object || std::ranges::find(object->components, component.type,
                                         &Gameplay::Layout::Component::type) != object->components.end())
            return;
        document_.store("Attach " + component.type);
        object->components.push_back(component);
        refreshAt_ = {};
    }
    void create() {
        const auto kind = creator_.kind;
        if (kind == Creator::Component && components_.find(creator_.name)) {
            report(fail("Component already exists"), {});
            return;
        }
        if (auto result = creator_.save(); !result) {
            report(std::move(result), {});
            return;
        }
        if (kind == Creator::Material && components_.materials.create)
            components_.materials.assign(document_, "materials/" + creator_.name + ".mat");
        components_.materials.close();
        openSource(creator_.path());
        if (kind == Creator::Graph) {
            report({}, "Created " + creator_.name);
            return;
        }
        auto& edit = document_.edit;
        auto* object = edit.object();
        if (kind == Creator::Component || kind == Creator::Shader || kind == Creator::Material || kind == Creator::Palette) {
            auto status = build_.start();
            if (status && kind == Creator::Component && object) {
                pendingType_ = creator_.name;
                pendingScene_ = edit.scene().name;
                pendingObject_ = object->name;
            }
            report(std::move(status), "Created " + creator_.name + " - building");
        } else {
            auto type = (kind == Creator::Screen ? "UI/" : "Lua/") + creator_.name + ".lua";
            if (object)
                attach({type, {}});
            report({}, object ? "Attached " + type + " to " + object->name
                              : "Created " + type + " - select an object and use Add Component");
        }
    }
    void finishBuild() {
        auto status = build_.finish();
        previewFailed_ = false;
        if (status)
            status = reloadModule();
        if (std::exchange(playAfterBuild_, false) && status) {
            togglePlay(true);
            return;
        }
        auto name = std::exchange(pendingType_, {});
        if (!status || name.empty()) {
            report(std::move(status), "Game module ready");
            return;
        }
        auto& edit = document_.edit;
        auto* obj = edit.object();
        auto* source = components_.find(name);
        if (source && obj && obj->name == pendingObject_ && edit.scene().name == pendingScene_) {
            attach(source->value);
            report({}, "Attached " + name + " to " + obj->name);
        } else
            report({}, "Use Add Component to attach " + name);
    }
    void build() {
        if (script_.active && script_.dirty())
            script_.save();
        if (!script_.active || !script_.dirty())
            report(build_.start(), "Building " ALPHA_GAME_NAME "Play");
    }
    void newScene(bool add3d) {
        auto& edit = document_.edit;
        auto& scenes = edit.data.scenes;
        document_.store(add3d ? "New 3D scene" : "New 2D scene");
        int i = 1;
        while (std::ranges::find(scenes, "Scene " + std::to_string(i), &Scene::name) != scenes.end())
            ++i;
        edit.page = int(scenes.size());
        scenes.push_back({"Scene " + std::to_string(i), {}});
        if (add3d)
            edit.scene().append(
                {"Main Camera", "Camera", 320, 260, 48, 100, "#cccccc", 520, 100, -23, 32, 0});
        resetView();
        select(add3d ? 0 : -1);
    }
    void deleteScene() {
        auto& e = document_.edit;
        if (e.data.scenes.size() <= 1)
            return;
        document_.store("Delete scene " + e.scene().name);
        e.data.scenes.erase(e.data.scenes.begin() + e.page);
        e.page = 0;
        resetView();
        select(-1);
    }
    void duplicate() {
        auto& e = document_.edit;
        auto* o = e.object();
        if (!o)
            return;
        auto next = e.scene();
        int index = next.duplicate(e.index);
        if (index < 0) {
            report(fail("Cannot duplicate invalid hierarchy"), {});
            return;
        }
        document_.store("Duplicate " + o->name);
        e.scene() = std::move(next);
        select(index);
    }
    void save() {
        if (!script_.saveAll()) {
            report(fail(script_.info), {});
            return;
        }
        if (document_.dirty) report(document_.save(), "Saved assets/scenes.json");
        else report({}, "Saved assets");
    }
    void example() {
        if (play_.playing())
            return;
        if (style_.safe())
            style_.toggleSafe(ui_, panels_);
        style_.example = !style_.example;
        field_.clear();
        script_.hide();
        refreshAt_ = {};
        resetView();
    }
    void action(std::string_view key) {
        if (key == "Example") {
            example();
            return;
        }
        if (key == "History") {
            history_.toggle(script_.active);
            return;
        }
        if (key == "TogglePlay" || (key == "Play" && !play_.playing()) ||
            (key == "Stop" && play_.playing())) {
            togglePlay();
            return;
        }
        if (play_.playing()) {
            if (key == "Pause")
                play_.paused = !play_.paused;
            if (key == "Step")
                play_.paused = play_.step = true;
            return;
        }
        if (key == "EditorUI")
            openStyle();
        else if (key == "Save")
            save();
        else if (key == "SaveScene")
            report(document_.save(), "Scene saved");
        else if (key == "Reload" && !script_.dirty()) {
            report(document_.load(), "Reloaded assets/scenes.json");
            resetView();
            select(-1);
        } else if (key == "New")
            addObject();
        else if (key == "NewChild" && document_.edit.object())
            addObject(true);
        else if (key == "Unparent" && document_.edit.object())
            reparent(document_.edit.index, -1);
        else if (key == "New2D" || key == "New3D")
            newScene(key == "New3D");
        else if (key == "DeleteScene")
            deleteScene();
        else if (key == "Delete")
            eraseObject();
        else if (key == "Duplicate")
            duplicate();
        else if (key == "Project" || key == "Scripts" || key == "Files" || key == "Refresh") {
            if (key != "Refresh") {
                files_.active = key == "Files";
                script_.scripts = key == "Scripts";
            }
            files_.refresh();
            script_.refresh();
            components_.invalidate();
        } else if (key == "CloseFile")
            script_.hide();
        else if (key == "Expand")
            script_.wide = !script_.wide;
        else if (key == "Preview")
            previewEnabled_ = !previewEnabled_;
        else if (key == "AddComponent" && document_.edit.object()) {
            script_.hide();
            creator_.active = false;
            components_.open();
            field_ = "Search";
            draft_.clear();
        } else if (key == "NewComponent" || key == "NewScript" || key == "NewUI" || key == "NewShader" ||
                   key == "NewMaterial" || key == "NewDialogue") {
            beginCreate();
            if (creator_.active)
                creator_.choose(key == "NewScript"     ? Creator::Script
                                : key == "NewUI"       ? Creator::Screen
                                : key == "NewShader"   ? Creator::Shader
                                : key == "NewMaterial" ? Creator::Material
                                : key == "NewDialogue" ? Creator::Graph
                                                       : Creator::Component);
        } else if (key == "UndoScene" || key == "RedoScene")
            document_.undo(key == "RedoScene");
        else if (key == "Fit")
            resetView();
        else if (key == "Focus")
            focusRequested_ = true;
        else if (key == "Grid")
            grid_ = !grid_;
        else if (key == "Snap")
            snap_ = !snap_;
        else if (key == "Create")
            beginCreate();
        else if (key == "Build" && !build_.running())
            build();
        else if (key == "Undo" || key == "Redo") {
            if (script_.active)
                script_.undo(key == "Redo");
            else
                document_.undo(key == "Redo");
        } else
            report(fail("Unavailable editor action - " + std::string(key)), {});
    }
    void toolbar() {
        const int mid = std::max(550, ui_.width / 2);
        const Box playButton{mid - 90, 6, 60, 26};
        if (ui_.click(playButton))
            togglePlay();
        const bool edit = !play_.playing();
        ui_.fill({0, 0, ui_.width, 38}, 0x303030);
        ui_.text({12, 0, 128, 38}, "AlphaEngine", 0xf2f2f2);
        bool code = script_.active;
        const auto save = script_.pending() ? "Save All" : document_.dirty ? "Save *" : "Save";
        if (ui_.button({124, 7, 58, 24}, save, false, edit)) {
            this->save();
        }
        if (ui_.button({186, 7, 50, 24}, "Undo", false, edit)) {
            if (code)
                script_.undo(false);
            else
                document_.undo();
        }
        if (ui_.button({237, 7, 50, 24}, "Redo", false, edit)) {
            if (code)
                script_.undo(true);
            else
                document_.undo(true);
        }
        if (ui_.button({295, 7, 70, 24}, build_.running() ? "Building" : "Build", false,
                       edit && !build_.running())) {
            build();
        }
        if (ui_.button({370, 7, 83, 24}, "Editor UI",
                       script_.active && script_.document().path == EditorStyle::path, edit))
            openStyle();
        style_.toolbar(ui_, mid + 105, ui_.width - 226, edit, [&](auto key) { action(key); });
        if (ui_.width >= 1150 && ui_.button({ui_.width - 216, 7, 78, 24}, "History", history_.open, edit))
            history_.toggle(script_.active);
        ui_.button(playButton, edit ? "Play" : "Stop", !edit, !build_.running());
        if (ui_.button({mid - 29, 6, 60, 26}, "Pause", play_.paused && !edit, !edit))
            play_.paused = !play_.paused;
        if (ui_.button({mid + 32, 6, 60, 26}, "Step", false, !edit))
            play_.paused = play_.step = true;
        if (ui_.width > mid + 320)
            ui_.text({ui_.width - 130, 0, 120, 38},
                     edit ? ALPHA_GAME_NAME
                          : std::string(play_.name()) + "   /   Frame " + std::to_string(play_.frames),
                     dim);
    }

    void hierarchy(int width, int bottom) {
        tree_.draw(
            ui_, width, bottom, document_, !play_.playing(),
            [&](int i) {
                select(i);
                if (i >= 0 && ui_.gestures.twice && !play_.playing())
                    navigation_.focus = true;
            },
            [&](bool child) { addObject(child); }, [&](int i, int parent) { reparent(i, parent); });
    }
    SpriteLibrary spriteLibrary_;
    const SpriteClip* spriteFor(const Object& object) {
        if (!object.material.starts_with("materials/sprites/") || previewFailed_ || build_.running()) return nullptr;
        static const std::filesystem::path root = ALPHA_PROJECT_ROOT "/assets";
        auto found = spriteLibrary_.find(root,object.material);
        if (!found) { report(fail(found.error()),{}); return nullptr; }
        return *found;
    }
    void sliceSprite(bool alpha) {
        auto& sprite = asset_.sprites;
        if (!alpha) return report(sprite.sliceGrid(),"Sliced grid");
        auto texture = runtime_.resources().load<Texture>(sprite.texture);
        if (!texture) return report(fail(texture.error()),{});
        report(sprite.sliceAlpha(**texture),"Sliced by alpha");
    }
    void saveSprite(bool add,bool separate=false) {
        if (!asset_.slicing() || build_.running()) return;
        auto& scene = document_.edit.scene();
        if (add && scene.spatial()) {
            report(fail("Choose a 2D scene to add a sprite"), {});
            return;
        }
        auto key = asset_.sprites.save(std::filesystem::path(ALPHA_PROJECT_ROOT) / "assets",
                                       std::filesystem::path(ALPHA_EDITOR_BUILD) / "bin/assets",
                                       [&](const auto& path) { return script_.modified(path); },
                                       [&](const auto& path) { return runtime_.invalidateResource(path); },separate);
        if (!key) { report(fail(key.error()), {}); return; }
        files_.refresh();
        components_.materials.close();
        spriteLibrary_.clear();
        if (add) {
            auto clip = asset_.sprites.clip();
            auto b = clip.frames[0];
            double factor = std::min({1., 320./b.w, 240./b.h});
            int w = std::max(1,int(b.w*factor)), h = std::max(1,int(b.h*factor));
            Object object{asset_.sprites.name.substr(0,31), "Block", 160+int(w*(clip.settings.pivotX*.001f-.5f)),
                          120+int(h*(clip.settings.pivotY*.001f-.5f)), w, h, "#ffffff"};
            object.material = *key;
            document_.store("Add sprite");
            select(scene.append(std::move(object)));
        }
        report({}, "Saved " + *key);
    }
    void previewAsset(const std::filesystem::path& path) {
        script_.hide();
        if (script_.active) return;
        creator_.active = false;
        field_.clear();
        components_.reset();
        sceneMouse_.cancel();
        const auto assets = std::filesystem::path(ALPHA_PROJECT_ROOT)/"assets";
        if (ModelImport::image(path)) {
            auto key = AssetDrop::importImage(runtime_,path,assets,std::filesystem::path(ALPHA_EDITOR_BUILD)/"bin/assets");
            if (!key) { report(fail(key.error()),{}); return; }
            if (assets/ *key != path) files_.refresh();
            report(asset_.open(runtime_,assets/ *key,assets),"Preview " + *key);
        } else if (auto result = asset_.open(runtime_,path,assets); !result)
            report(fail(result.error()), {});
    }
    void browse(const std::filesystem::path& path) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto relative = path.lexically_relative(ALPHA_PROJECT_ROOT);
        if (relative.empty() || *relative.begin() == ".." || fs::canonical(path, ec) != path || ec ||
            !fs::is_regular_file(path, ec)) {
            files_.refresh();
            return;
        }
        originAsset_.clear();
        auto ext = AssetDrop::extension(path);
        bool draggable = AssetDrop::model(path) || ext == ".mat" || ext == ".mtl";
        if (draggable) drop_.begin(path, ui_.mouse.x, ui_.mouse.y);
        if (!build_.running() && !play_.playing() && *relative.begin() == "assets" && (draggable || ModelImport::image(path))) {
            pendingPreview_ = path;
            return;
        }
        asset_.close();
        if (relative.parent_path() == "assets/origins" && originName(path.filename().generic_string())) {
            originAsset_ = path.filename().generic_string();
            script_.hide();
            creator_.active = false;
            field_.clear();
            components_.reset();
            return;
        }
        if (AssetDrop::model(path)) {
            report({}, "Drag model onto a 3D scene");
            return;
        }
        auto size = fs::file_size(path, ec);
        if (ec)
            return;
        if (!FileTree::editable(path) || size > 2 * 1024 * 1024) {
            report({}, relative.generic_string() + "   " + std::to_string(size) + " bytes");
            return;
        }
        creator_.active = false;
        field_.clear();
        script_.browse(path);
    }
    void dropAsset(const std::filesystem::path& file, bool place) {
        if (ModelImport::image(file)) {
            previewAsset(file);
            return;
        }
        auto& edit=document_.edit;
        const auto assets=std::filesystem::path(ALPHA_PROJECT_ROOT)/"assets";
        const auto relative=file.lexically_relative(assets).generic_string();
        if (place && !relative.empty() && materialPath(relative) && edit.object() && edit.object()->role!="Camera") {
            document_.store("Assign material");
            edit.object()->material=relative;
            select(edit.index);
            report({},"Assigned "+relative);
            return;
        }
        auto path=AssetDrop::import(runtime_,file,assets,std::filesystem::path(ALPHA_EDITOR_BUILD)/"bin/assets");
        if (!path) {report(fail(path.error()),{});return;}
        files_.refresh();
        if (path->parts.empty()) {
            std::string key;
            if (path->key.ends_with(".mat")) key = path->key;
            else if (path->paints.size() == 1) key = path->paints.begin()->second;
            if (place && !key.empty() && edit.object() && edit.object()->role != "Camera") {
                document_.store("Assign material");
                edit.object()->material = key;
                select(edit.index);
            }
            report({}, "Imported " + path->key + "   " + path->warning);
            return;
        }
        if (!place || !edit.scene().spatial() || DialogueGraph::editing(script_)) {
            report({},"Imported "+path->key+"   Drag from Files to a 3D scene");
            return;
        }
        auto& camera=edit.scene().objects[edit.scene().camera()];
        auto point=TransformTool::point(sceneView_.camera().eye(camera),camera,view_,ui_.mouse.x,ui_.mouse.y);
        select(AssetDrop::add(document_,*path,point));
        focusRequested_=true;
        report({}, "Added " + path->key + " (" + std::to_string(path->parts.size()) + " parts) " + path->warning);
    }
    void project(int width, int bottom) {
        auto& edit = document_.edit;
        auto& scenes = edit.data.scenes;
        ui_.fill({0, bottom + 2, width, ui_.height - bottom - 25}, panel);
        const bool idle = !play_.playing();
        const bool scripts = idle && script_.scripts && !files_.active;
        const bool files = idle && files_.active;
        const bool narrow = width < 260;
        const int createWidth = width < 204 ? 25 : narrow ? 55 : 76;
        const int tabs = std::min(174, width - createWidth - 12);
        const int first = tabs * 34 / 100;
        const int second = tabs * 70 / 100;
        if (ui_.button({width - createWidth - 4, bottom + 5, createWidth, 22},
                       width < 204 ? "+" : narrow ? "Create" : "+ Create", creator_.active,
                       idle && !build_.running()))
            beginCreate();
        if (ui_.button({4, bottom + 5, first - 2, 22}, "Scenes", !files && !scripts, idle))
            files_.active = script_.scripts = false;
        if (ui_.button({4 + first, bottom + 5, second - first - 2, 22}, "Scripts", scripts, idle)) {
            files_.active = false;
            script_.scripts = true;
            script_.refresh();
        }
        if (ui_.button({4 + second, bottom + 5, tabs - second, 22}, "Files", files, idle)) {
            files_.active = true;
            files_.refresh();
        }
        if (idle && files_.active) {
            files_.draw(ui_, width, bottom + 31, [&](const auto& path) { return script_.modified(path); },
                        [&](const auto& path) { browse(path); });
            return;
        }
        if (idle && script_.scripts) {
            script_.project(ui_, width, bottom + 2);
            return;
        }
        const int tab = std::clamp((width - 114) / 2, 32, 53);
        const int footer = ui_.height - 48;
        bool add3d = ui_.button({width - tab - 4, footer, tab - 2, 22}, "+3D", false, idle);
        if (add3d ||
            ui_.button({width - tab * 2 - 4, footer, tab - 2, 22}, "+2D", false, idle)) {
            newScene(add3d);
        }
        const int rows = std::max(1, (ui_.height - bottom - 82) / 22);
        offset_ += ui_.scroll({0, bottom, width, ui_.height - bottom - 23});
        offset_ = std::clamp(offset_, 0, std::max(0, int(scenes.size()) - rows));
        for (int i = offset_; i < std::min(int(scenes.size()), offset_ + rows); ++i) {
            Box row{5, bottom + 32 + (i - offset_) * 22, width - 10, 22};
            if (ui_.button(row, scenes[i].name, edit.page == i, !play_.playing())) {
                edit.page = i;
                resetView();
                tree_.reset();
                select(-1);
            }
        }
        if (int(scenes.size()) > rows) {
            const int page = std::min(50, (width - 2 * tab - 12) / 2);
            if (ui_.button({5, footer, page - 2, 22}, page < 43 ? "<" : "Prev"))
                offset_ -= rows;
            if (ui_.button({5 + page, footer, page - 2, 22}, page < 43 ? ">" : "Next"))
                offset_ += rows;
        }
    }

    void field(int y, std::string title, std::string value, std::string key = {}) {
        if (key.empty())
            key = title;
        int offset = title.contains('.') ? std::clamp(int(title.size()) * 8 + 20, 85,
                                                      std::max(85, ui_.width - panels_.right - 88))
                                         : 85;
        Box input{panels_.right + offset, y, ui_.width - panels_.right - offset - 13, 24};
        ui_.text({panels_.right + 12, y, offset - 15, 24}, title, dim);
        editBox(input, value, key);
    }
    void editBox(Box input, const std::string& value, const std::string& key) {
        int y = input.y;
        ui_.fill(input, 0x242424);
        ui_.outline(input, key == field_ ? blue : border);
        ui_.text({input.x + 6, y, input.w - 10, 24}, key == field_ ? draft_ + "|" : value);
        if (!play_.playing() && ui_.click(input)) {
            field_ = key;
            draft_ = value;
        }
    }
    void originResult(Status result, const std::string& message) {
        if (result) {
            select(document_.edit.index);
            tree_.reset();
            files_.refresh();
            refreshAt_ = {};
        }
        report(std::move(result), message);
    }
    void originControls(int x, int y, int w, Object& object, bool edit) {
        if (object.origin.empty()) {
            if (ui_.button({x, y, w, 24}, "Create Origin", false, edit))
                originResult(Origin::create(document_), "Created Origin in assets/origins");
            return;
        }
        ui_.text({x, y, w, 22}, "Origin / " + object.origin, 0x93c5f5);
        if (ui_.button({x, y + 23, w * 2 / 5 - 2, 24}, "Apply All", false, edit)) {
            originResult(Origin::apply(document_), "Updated all instances - Save to write Origin");
            return;
        }
        if (ui_.button({x + w * 2 / 5, y + 23, w * 3 / 10 - 2, 24}, "Revert", false, edit)) {
            originResult(Origin::insert(document_, object.origin, true), "Restored Origin");
            return;
        }
        if (ui_.button({x + w * 7 / 10, y + 23, w * 3 / 10, 24}, "Unpack", false, edit)) {
            document_.store("Unpack Origin");
            object.origin.clear();
        }
    }
    void inspector() {
        if (creator_.active) {
            if (creator_.draw(
                    ui_, panels_.right + 12, ui_.width - panels_.right - 24, field_,
                    [&](int y, auto label, auto value) { field(y, label, value); },
                    document_.edit.object() != nullptr, build_.running()))
                create();
            if (!creator_.active)
                components_.materials.close();
            return;
        }
        if (script_.active) {
            originAsset_.clear();
            script_.draw(ui_, panels_.right);
            return;
        }
        auto& e = document_.edit;
        const bool edit = !play_.playing();
        const int x = panels_.right + 12, w = ui_.width - panels_.right - 24;
        ui_.fill({panels_.right, 40, ui_.width - panels_.right, ui_.height - 63}, panel);
        if (asset_.active() && edit) {
            asset_.inspector(ui_, x, w,
                [&](int y, auto label, auto value, auto key) { field(y, label, value, key); },
                [&](bool add,bool separate=false) { saveSprite(add,separate); },
                [&](const auto& key) { openSource(std::filesystem::path(ALPHA_PROJECT_ROOT)/"assets"/key); },
                [&](bool alpha) { sliceSprite(alpha); });
            return;
        }
        ui_.text({x, 40, w, 26}, "Inspector");
        field(78, "Scene", e.scene().name);
        if (ui_.button({x, 110, w, 23}, "Delete Scene", false, edit && e.data.scenes.size() > 1)) {
            deleteScene();
        }
        if (!originAsset_.empty() && edit) {
            ui_.text({x, 161, w, 24}, "Origin", 0x93c5f5);
            ui_.text({x, 190, w, 24}, originAsset_);
            if (ui_.button({x, 226, w, 25}, "Add to scene", true))
                originResult(Origin::insert(document_, originAsset_), "Added Origin");
            else if (ui_.button({x, 256, w, 24}, "Cancel"))
                originAsset_.clear();
            return;
        }
        auto* o = e.object();
        if (!o) {
            ui_.text({x, 160, w, 24}, "No selection", dim);
            return;
        }
        auto* object = edit ? nullptr : play_.object(runtime_, e.index);
        if (!edit && !object) {
            ui_.text({x, 160, w, 24}, "Object destroyed", dim);
            return;
        }
        auto& materials = components_.materials;
        if (materials.draw(ui_, document_, x, w, edit)) {
            if (materials.create) {
                beginCreate();
                if (creator_.active)
                    creator_.choose(Creator::Material);
                else
                    materials.close();
            }
            return;
        }
        if (!materials.requested.empty()) {
            openSource(std::filesystem::path(ALPHA_PROJECT_ROOT) / std::exchange(materials.requested, {}));
            return;
        }
        if (components_.draw(ui_, document_, x, w, object, field_, draft_,
                             [&](int y, const auto& label, const auto& value, const auto& key) {
                                 field(y, label, value, key);
                             })) {
            if (std::exchange(components_.createRequested, false))
                beginCreate();
            else if (!components_.requested.empty())
                openSource(std::filesystem::path(ALPHA_PROJECT_ROOT) /
                               std::exchange(components_.requested, {}),
                           components_.line);
            return;
        }
        const int parent = e.scene().indexOf(o->parent);
        auto parentRow = [&](int top) {
            ui_.text({x, top, 53, 23}, "Parent", dim);
            if (parent < 0)
                ui_.text({x + 60, top, w - 60, 23}, "Scene root");
            else {
                if (ui_.button({x + 54, top, w - 126, 23}, e.scene().objects[parent].name))
                    select(parent);
                if (ui_.button({x + w - 70, top, 70, 23}, "Detach", false, edit))
                    reparent(e.index, -1);
            }
        };
        Object live;
        if (object) {
            live = {o->name, o->role, o->x, o->y, o->width, o->height, o->color, o->z, o->depth};
            if (auto* mesh = object->getComponent<MeshRenderer>()) live.model = mesh->model.path;
            if (auto* material = object->getComponent<Material>())
                live.material = material->source;
            auto t = object->transform();
            float unit = o->spatial() ? 100.f : 1.f;
            live.x = std::lround(t.position.x * unit);
            live.y = std::lround(t.position.y * unit);
            live.z = std::lround(t.position.z * unit);
            live.rx = std::lround(t.rotation.x);
            live.ry = std::lround(t.rotation.y);
            live.rz = std::lround(t.rotation.z);
            if (o->spatial() && o->role != "Camera") {
                live.scaleX = t.scale.x / (o->width * .01f);
                live.scaleY = t.scale.y / (o->height * .01f);
                live.scaleZ = t.scale.z / (o->depth * .01f);
            }
            o = &live;
        }
        field(188, "Name", o->name);
        if (o->spatial()) {
            auto num = [](double v) {
                char text[32];
                auto r = std::to_chars(text, text + sizeof(text), v, std::chars_format::general, 7);
                return std::string(text, r.ptr);
            };
            auto& scene = e.scene();
            ui_.text({x, 219, 69, 24}, "1 unit =", dim);
            editBox({x + 73, 219, w - 141, 24}, num(scene.unitScale), "Unit size");
            if (ui_.button({x + w - 65, 219, 65, 24}, scene.unitAlias.empty() ? "Units" : scene.unitAlias,
                           false, edit)) {
                document_.store("Change unit label");
                scene.unitAlias = scene.unitAlias.empty() ? "m" : scene.unitAlias == "m" ? "ft" : "";
            }
            const int step = (w - 72) / 3;
            for (int i = 0; i < 3; ++i)
                ui_.text({x + 73 + i * step, 247, step - 3, 18}, i == 0 ? "X" : i == 1 ? "Y" : "Z",
                         i == 0 ? 0xe58d88 : i == 1 ? 0x97ca96 : 0x81b4e1, true);
            auto row = [&](int y, const std::string& title, const char* kx, const char* ky, const char* kz,
                           double vx, double vy, double vz) {
                ui_.text({x, y, 71, 24}, title, dim);
                editBox({x + 73, y, step - 3, 24}, num(vx), kx);
                editBox({x + 73 + step, y, step - 3, 24}, num(vy), ky);
                editBox({x + 73 + step * 2, y, step - 3, 24}, num(vz), kz);
            };
            const auto suffix = scene.unitAlias.empty() ? "" : " " + scene.unitAlias;
            row(268, "Pos" + suffix, "X", "Y", "Z", scene.display(o->x), scene.display(o->y), scene.display(o->z));
            row(298, "Rotation", "Rot X", "Rot Y", "Rot Z", o->rx, o->ry, o->rz);
            if (o->role == "Camera") {
                auto* lens = object ? object->getComponent<Camera3D>() : nullptr;
                field(328, "FOV", std::to_string(lens ? int(lens->verticalFov) : o->width));
                field(358, "Priority", std::to_string(lens ? lens->priority : o->cameraPriority()));
            } else {
                row(328, "Size" + suffix, "Width", "Height", "Depth", scene.display(o->width),
                    scene.display(o->height), scene.display(o->depth));
                row(358, "Scale", "Scale X", "Scale Y", "Scale Z", o->scaleX, o->scaleY, o->scaleZ);
                field(392, "Color", o->color);
                ui_.rawFill({x, 420, w, 5}, o->rgb());
                if (o->role=="Model") ui_.text({x,433,w,24},o->model,0xadc9e4);
                else if (ui_.button({x, 433, w, 24}, o->role, false, edit)) {
                    document_.store("Change shape");
                    o->role = o->role == "Cube" ? "Pyramid" : "Cube";
                }
            }
        } else {
            field(218, "X", std::to_string(o->x));
            field(248, "Y", std::to_string(o->y));
            field(278, "Width", std::to_string(o->width));
            field(308, "Height", std::to_string(o->height));
            ui_.fill({panels_.right, 346, ui_.width - panels_.right, 27}, 0x303030);
            field(347, "Rot Z", std::to_string(o->rz));
            field(384, "Color", o->color);
            ui_.rawFill({x, 414, w, 8}, o->rgb());
            ui_.text({x, 432, 66, 24}, "Role", dim);
            if (ui_.button({panels_.right + 85, 432, w - 73, 24}, o->role, false, edit)) {
                document_.store("Change role");
                o->role = o->role == "Player" ? "Exit" : o->role == "Exit" ? "Block" : "Player";
                if (!e.data.validate(document_.catalog))
                    o->role = "Exit";
            }
        }
        if (o->role != "Camera") materials.field(ui_, x, 462, w, o->material, edit);
        int actions = o->role == "Camera" ? 392 : 494;
        parentRow(actions + 32);
        if (ui_.button({x, actions, w / 2 - 2, 25}, "Duplicate", false, edit)) {
            duplicate();
        }
        if (ui_.button({x + w / 2, actions, w / 2, 25}, "Delete", false, edit && e.scene().canErase(e.index))) {
            eraseObject();
            return;
        }
        if (e.object() && edit)
            originControls(x, actions + 62, w, *e.object(), edit);
    }

    Box nativeView() const {
        return {panels_.left + 2, 40, panels_.right - panels_.left - 4, panels_.bottom - 40};
    }
    Status viewport() { return viewport(nativeView(), true); }
    Status viewport(Box region, bool header) {
        int a = region.x, w = region.w, right = a + w + 2, top = region.y + (header ? 31 : 0),
            bottom = region.y + region.h;
        const bool spatial = document_.edit.scene().spatial();
        if (!play_.playing() && asset_.active()) {
            view_ = region;
            scale_ = 1;
            styled_ = true;
            if (auto result = asset_.draw(runtime_,ui_,region,tiles_); !result) {
                report(fail(result.error()), {});
                asset_.close();
            }
            return {};
        }
        if (!play_.playing() && DialogueGraph::editing(script_)) {
            view_ = {a, top, w, bottom - top};
            scale_ = 1;
            graph_.draw(script_, ui_, region);
            return {};
        }
        if (header) {
            ui_.fill({a, region.y, w, 31}, 0x303030);
            if (w >= 360 || !document_.edit.scene().spatial() || play_.playing())
                ui_.text({a + 12, region.y, 92, 31}, play_.playing() ? "Game" : "Scene", 0xffffff);
            if (!play_.playing() && w >= (spatial ? 515 : 425)) {
                const auto& files = script_.files();
                if (ui_.button({a + 88, region.y + 4, 91, 22}, "Graph")) {
                    auto graph = std::ranges::find_if(files, DialogueGraph::matches);
                    if (graph == files.end()) {
                        beginCreate();
                        if (creator_.active) creator_.choose(Creator::Graph);
                    } else {
                        auto path = DialogueGraph::matches(script_.document().path) ? script_.document().path : *graph;
                        openSource(path);
                    }
                    return {};
                }
            } else if (w >= 550)
                ui_.text({a + 88, region.y, 130, 31}, "320 x 240", dim);
            if (!spatial && !play_.playing() && w >= 530 && !DialoguePreview::source().empty() &&
                ui_.button({a + 193, region.y + 4, 85, 22}, "Dialogue", dialogue_.editing(script_))) {
                if (dialogue_.editing(script_))
                    script_.hide();
                else
                    openSource(DialoguePreview::source());
            }
            if (!play_.playing() && w >= (spatial ? 696 : 644))
                transform_.controls(ui_,a+(spatial?185:285),region.y+4,spatial);
            if (w >= 280 && spatial && !play_.playing())
                sceneView_.controls(ui_, right - 274, navigation_, region.y + 4);
            if (!play_.playing() && w >= (spatial ? 430 : 350)) {
                int focusX = right - (spatial ? 333 : 246);
                if (ui_.button({focusX, region.y + 4, 57, 22}, "Focus", false,
                               document_.edit.object() != nullptr))
                    navigation_.focus = true;
            }
            if (w >= 190 && !spatial && !play_.playing() &&
                !dialogue_.toolbar(script_, ui_, {right - 187, region.y + 4, 180, 22})) {
                if (ui_.button({right - 187, region.y + 4, 50, 22}, "Fit",
                               canvas_.zoom == 1 && canvas_.x == 160 && canvas_.y == 120))
                    navigation_.reset = true;
                if (ui_.button({right - 135, region.y + 4, 60, 22}, "Grid", grid_))
                    grid_ = !grid_;
                if (ui_.button({right - 73, region.y + 4, 66, 22}, "Snap 8", snap_))
                    snap_ = !snap_;
            }
        }
        scale_ = std::max(.1f, std::min((w - 24) / 320.f, (bottom - top - 23) / 240.f));
        int vw = int(320 * scale_), vh = int(240 * scale_);
        view_ = {a + (w - vw) / 2, top + (bottom - top - vh) / 2, vw, vh};
        const int x = view_.x, y = view_.y;
        if (play_.playing() || spatial) {
            ui_.fill({a, top, w, y - top}, 0x222222);
            ui_.fill({a, y, x - a, vh}, 0x222222);
            ui_.fill({x + vw, y, right - 2 - x - vw, vh}, 0x222222);
            ui_.fill({a, y + vh, w, bottom - y - vh}, 0x222222);
        }
        Gameplay::Layout::View view{x, y, unsigned(vw), unsigned(vh)};
        if (play_.playing()) {
            play_.view(view);
            return {};
        }
        if (spatial) {
            auto& edit=document_.edit;
            auto& camera=edit.scene().objects[edit.scene().camera()];
            transform_.update(document_,ui_.mouse,snap_,view_,sceneView_.camera().eye(camera));
            auto status = sceneView_.draw(runtime_, ui_, view, document_.edit, navigation_,tiles_,
                                          [&](const auto& path) { return previewSurface(path); });
            if (ui_.click(view_) && !navigation_.moving()) {
                select(edit.index);
                if (!ui_.gestures.twice) transform_.begin(document_,ui_.mouse.x,ui_.mouse.y);
            }
            if (!status && !testing_) {
                if (message_!=status.error()) report(std::move(status),{});
                return {};
            }
            return status;
        }
        auto& edit = document_.edit;
        auto& objects = edit.scene().objects;
        canvas_.update(navigation_, edit.object(), view_, scale_);
        const float scale = scale_ * canvas_.zoom;
        const int originX = int(std::lround(x + vw * .5f - canvas_.x * scale));
        const int originY = int(std::lround(y + vh * .5f - canvas_.y * scale));
        const Box area{a, top, w, bottom - top};
        auto clip = [](Box r, Box bounds) {
            int l = std::max(r.x, bounds.x), t = std::max(r.y, bounds.y);
            int rgt = std::min(r.x + r.w, bounds.x + bounds.w);
            int btm = std::min(r.y + r.h, bounds.y + bounds.h);
            return Box{l, t, std::max(0, rgt - l), std::max(0, btm - t)};
        };
        const auto visible = clip({originX, originY, int(320 * scale), int(240 * scale)}, area);
        auto& frame = runtime_.draw();
        bool drawn = true;
        auto fill = [&](Box box, unsigned rgb, const Material* material = nullptr) {
            if (box.w > 0 && box.h > 0)
                drawn &= frame.fill(box.x, box.y, box.w, box.h, rgb, {.material = material});
        };
        fill(area, 0x222222);
        fill(visible, 0x292c30);
        if (grid_) {
            for (int i = 0; i < 320; i += 16)
                fill(clip({originX + int(i * scale), visible.y, 1, visible.h}, visible),
                         i % 64 ? 0x34373b : 0x414449);
            for (int i = 0; i < 240; i += 16)
                fill(clip({visible.x, originY + int(i * scale), visible.w, 1}, visible),
                         i % 64 ? 0x34373b : 0x414449);
        }
        auto mx = (ui_.mouse.x - originX) / scale, my = (ui_.mouse.y - originY) / scale;
        if (!navigation_.moving() && !dialogue_.editing(script_) && ui_.click(area)) {
            select(-1);
            for (int i = int(objects.size()) - 1; ui_.hover(visible) && i >= 0; --i) {
                auto& o = objects[i];
                if (!TransformTool::hit(o,mx,my,spriteFor(o)))
                    continue;
                select(i);
                if (ui_.gestures.twice) {
                    canvas_.update({.focus = true}, &o, view_, scale_);
                    break;
                }
                if (transform_.rotating()) {
                    transform_.begin(document_,ui_.mouse.x,ui_.mouse.y,originX+o.x*scale,originY+o.y*scale);
                    break;
                }
                dx_ = mx - o.x;
                dy_ = my - o.y;
                dragPage_ = edit.page;
                dragRevision_ = document_.history().head();
                moved_ = false;
                movingBranch_ = edit.scene().branch(i);
                dragging_ = true;
                break;
            }
        }
        transform_.update(document_,ui_.mouse,snap_,view_);
        if (!ui_.mouse.down ||
            (dragging_ && (dragPage_ != edit.page || dragRevision_ != document_.history().head())))
            dragging_ = false;
        if (dragging_ && edit.object()) {
            auto* o = edit.object();
            const int step = snap_ ? 8 : 1;
            auto nx = std::clamp(int((mx - dx_) / step + .5f) * step, 0, 320);
            auto ny = std::clamp(int((my - dy_) / step + .5f) * step, 0, 240);
            if (o->x != nx || o->y != ny) {
                if (!moved_)
                    document_.store("Move " + o->name);
                moved_ = true;
                dragRevision_ = document_.history().head();
                edit.scene().move(movingBranch_, nx - o->x, ny - o->y);
            }
        } else
            moved_ = false;
        for (int i = 0; i < int(objects.size()); ++i) {
            const auto& o = objects[i];
            if (auto* sprite = spriteFor(o)) {
                styled_ = true;
                drawn &= TransformTool::sprite(frame,o,originX+o.x*scale,originY+o.y*scale,scale,*sprite,i==edit.index,visible);
                continue;
            }
            if(o.rz) {
                float px=originX+o.x*scale, py=originY+o.y*scale;
                float radius=std::hypot(float(o.width),float(o.height))*scale*.5f;
                if(px+radius>=visible.x && py+radius>=visible.y && px-radius<=visible.x+visible.w && py-radius<=visible.y+visible.h)
                    drawn &= TransformTool::draw(frame,o,px,py,scale,previewSurface(o.material),i==edit.index);
                continue;
            }
            int l = originX + int((o.x - o.width * .5f) * scale);
            int t = originY + int((o.y - o.height * .5f) * scale);
            int r = originX + int((o.x + o.width * .5f) * scale);
            int b = originY + int((o.y + o.height * .5f) * scale);
            auto rect = clip({l, t, std::max(1, r - l), std::max(1, b - t)}, visible);
            if (!rect.w || !rect.h)
                continue;
            const Material* surface = previewSurface(o.material);
            if (surface && (rect.x != l || rect.y != t || rect.w != r - l || rect.h != b - t)) {
                Material cropped = *surface;
                cropped.offsetU = float(rect.x - l) / std::max(1, r - l);
                cropped.offsetV = float(rect.y - t) / std::max(1, b - t);
                cropped.scaleU = float(rect.w) / std::max(1, r - l);
                cropped.scaleV = float(rect.h) / std::max(1, b - t);
                surface = frame.style(std::move(cropped));
            }
            fill(rect, o.rgb(), surface);
            if (i == edit.index) {
                auto outline = clip({rect.x - 2, rect.y - 2, rect.w + 4, rect.h + 4}, area);
                fill({outline.x, outline.y, outline.w, 1}, 0xffa547);
                fill({outline.x, outline.y + outline.h - 1, outline.w, 1}, 0xffa547);
                fill({outline.x, outline.y, 1, outline.h}, 0xffa547);
                fill({outline.x + outline.w - 1, outline.y, 1, outline.h}, 0xffa547);
                for (int px : {l, r})
                    for (int py : {t, b})
                        fill(clip({px - 3, py - 3, 6, 6}, area), 0xffffff);
            }
        }
        if (dialogue_.editing(script_)) {
            dialogue_.draw(script_, ui_, runtime_, view_);
            styled_ = true;
        }
        if (!drawn)
            return fail("Scene preview exceeds the draw budget");
        return {};
    }

    bool moved_{};
    unsigned dragRevision_{};
    int dragPage_{};
    Camera2D camera_{};
    void diagnostic(std::string_view text) {
        if (text.empty() || play_.playing())
            return;
        const auto& files = script_.files();
        for (auto pos = text.find(':'); pos != text.npos; pos = text.find(':', pos + 1)) {
            unsigned line{};
            auto [end, err] = std::from_chars(text.data() + pos + 1, text.data() + text.size(), line);
            if (err != std::errc{} || line == 0 || end == text.data() + text.size() || *end != ':')
                continue;
            auto path = (std::filesystem::path(ALPHA_PROJECT_ROOT) / text.substr(0, pos)).lexically_normal();
            if (std::ranges::find(files, path) != files.end())
                openSource(path, line);
            return;
        }
    }
    void showConsole(Box box, bool output) {
        auto command = console_.draw(ui_, box, output);
        if (!command.empty())
            pendingCommand_ = std::move(command);
    }
    void console(int x, int y, int w) {
        const int h = ui_.height - y - 23;
        ui_.fill({x, y, w, h}, 0x303030);
        if (style_.tabs(ui_, {x, y, w, h}, !play_.playing(), [&](auto key) { action(key); }))
            return;
        if (!style_.hasTabs() && ui_.button({x + 3, y + 2, 84, 22}, "Console", !outputTab_))
            outputTab_ = false;
        if (ui_.button({style_.hasTabs() ? x + w - 76 : x + 89, y + 2, 73, 22},
                       outputTab_ && style_.hasTabs() ? "Back" : "Output", outputTab_))
            outputTab_ = !outputTab_;
        if (!style_.hasTabs() && w >= 240 &&
            ui_.button({x + w - 75, y + 2, 70, 22}, "Reload", false, !play_.playing() && !script_.active))
            action("Reload");
        showConsole({x, y + 27, w, h - 27}, outputTab_);
    }
    void statusBar(bool overScene) {
        ui_.fill({0, ui_.height - 22, ui_.width, 22}, 0x242424);
        ui_.text({10, ui_.height - 22, ui_.width - 20, 22},
                 script_.pending() ? "Unsaved assets    Ctrl + Shift + S   Save all"
                 : document_.dirty ? "Modified    assets/scenes.json"
                                   : "assets/scenes.json",
                 dim);
        if (!play_.playing() && ui_.width >= 900 && (navigation_.moving() || overScene)) {
            const char* hint =
                DialogueGraph::editing(script_) ? "MMB   Pan     Wheel   Zoom     F   Focus     Home   Fit     PgUp / PgDn   Dialogue"
                : transform_.rotating() && !navigation_.moving() ?
                    (document_.edit.scene().spatial() ? "Drag   Rotate     X / Y / Z   Axis     W   Move     Alt + LMB   Orbit" : "Drag   Rotate     W   Move     Snap   15 degrees")
                : navigation_.mode == Navigation::Look
                    ? "WASD   Move      Q / E   Down / Up      Shift   Fast      Release RMB   Exit"
                : document_.edit.scene().spatial()
                    ? "Wheel   Zoom      MMB   Pan      Alt + LMB / Shift + MMB   Orbit      RMB   Fly      "
                      "F   Focus      "
                      "Home   Reset"
                    : "Wheel   Zoom      MMB / RMB   Pan      F   Focus      Home   Fit";
            ui_.text({ui_.width - 710, ui_.height - 22, 705, 22}, hint, dim, true);
        }
    }

    void controls(const EditorFrame& frame) {
        for (const auto& item : frame.drawing.items) {
            auto b = item.box;
            const bool hover = ui_.hover(b);
            if (item.kind == "Button") {
                if (item.color < 0)
                    ui_.button(b, item.text, item.active, item.enabled);
                else {
                    ui_.rawFill(b, item.color);
                    ui_.outline(b, hover ? 0xffffff : 0x232323);
                    ui_.text(b, item.text, item.enabled ? 0xe0e0e0 : 0x808080, true);
                }
            } else if (item.kind == "Label")
                ui_.text(b, item.text, item.color < 0 ? 0xd0d0d0 : unsigned(item.color), item.center);
            else if (item.kind == "Fill")
                ui_.fill(b, item.color < 0 ? 0x303030 : item.color);
            else if (item.kind == "Outline")
                ui_.outline(b, item.color < 0 ? 0x1b1b1b : item.color);
            else if (item.kind == "Divider")
                ui_.fill(b, hover ? 0x538ac2 : 0x191919);
        }
    }
    void prepare(EditorFrame& frame) {
        frame.flags = {grid_, snap_, build_.running(), error_, false, previewEnabled_};
        frame.message = message_;
        auto& scene = document_.edit.scene();
        if (scene.spatial()) {
            auto& camera = sceneView_.camera();
            auto eye = camera.eye(scene.objects[scene.camera()]);
            frame.camera = {eye.position.x,
                            eye.position.y,
                            eye.position.z,
                            eye.rotation.x,
                            eye.rotation.y,
                            eye.rotation.z,
                            1,
                            camera.distance()};
        } else
            frame.camera = {canvas_.x, canvas_.y, 0, 0, 0, 0, canvas_.zoom};
        frame.focus = field_ == "LuaField" ? customFocus_ : "";
        if (!frame.focus.empty())
            frame.draft = draft_;
        frame.submitted = submitted_;
        frame.answer = answer_;
    }
    bool layout(EditorFrame& frame, float dt) {
        prepare(frame);
        bool applied = style_.update(dt, ui_, panels_, frame);
        submitted_.clear();
        if (!applied)
            return false;
        const bool custom = !frame.drawing.items.empty() || !frame.drawing.panes.empty();
        if (auto result = apply(frame); !result)
            report(std::move(result), {});
        return custom;
    }
    Status apply(EditorFrame& frame, bool fromConsole = false) {
        if (auto result = frame.commit([&](int i) { select(i); }); !result)
            return result;
        if (!frame.focus.empty() && !play_.playing()) {
            field_ = "LuaField";
            customFocus_ = frame.focus;
            draft_ = frame.draft;
        }
        if (frame.placeCamera) {
            auto& c = frame.camera;
            if (document_.edit.scene().spatial())
                sceneView_.camera().place({{c.x, c.y, c.z}, {c.rx, c.ry, c.rz}},
                                          std::clamp(c.distance, .15f, 3500.f));
            else
                canvas_ = {c.x, c.y, std::clamp(c.zoom, .25f, 32.f)};
        }
        grid_ = frame.flags.grid;
        snap_ = frame.flags.snap;
        previewEnabled_ = frame.flags.preview;
        for (const auto& [kind, arg] : frame.requests) {
            if (kind == "sceneHistory" && !play_.playing()) {
                document_.checkout(unsigned(std::atoi(arg.c_str())));
                restoreHistory();
            }
            if (kind == "codeHistory" && !play_.playing())
                script_.checkout(unsigned(std::atoi(arg.c_str())));
            if (kind == "replaceCode" && !play_.playing() && script_.active)
                script_.replaceAll(arg);
            if (kind == "log") {
                if (fromConsole)
                    output_.post(Output::Console, arg);
                else
                    report({}, arg);
            }
            if (kind == "open" && !play_.playing()) {
                const auto& files = script_.files();
                auto found = std::ranges::find(files, std::filesystem::path(ALPHA_PROJECT_ROOT) / arg);
                if (found == files.end())
                    report(fail("Unknown project file"), {});
                else {
                    auto path = *found;
                    openSource(path);
                }
            }
            if (kind == "command")
                action(arg);
        }
        return {};
    }
    void execute(std::string command, Window* window) {
        EditorFrame frame(document_, components_, script_, ui_, play_, runtime_, window);
        prepare(frame);
        auto status = commands_.execute(command, frame, [&](auto& edit) { return apply(edit, true); });
        if (!status)
            output_.post(Output::Console, status.error(), Output::Error);
    }
    Status drawFrame(Window* window, float dt = 1.f / 60) {
        const int page = document_.edit.page;
        const bool wasPlaying = play_.playing();
        if (asset_.slicing()) asset_.sprites.advance(dt);
        if (!asset_.warning.empty()) report(fail(std::exchange(asset_.warning,{})),{});
        if (build_.ready())
            finishBuild();
        if (window && window->isKeyPressed(SDL_SCANCODE_ESCAPE)) {
            tree_.cancel();
            components_.materials.close();
        }
        if (window && window->isKeyPressed(SDL_SCANCODE_F7))
            example();
        if (window && window->isKeyPressed(SDL_SCANCODE_F8))
            history_.toggle(script_.active);
        bool closingHistory = history_.open;
        if (history_.open && window && window->isKeyPressed(SDL_SCANCODE_ESCAPE))
            history_.open = false;
        const auto pointer = ui_.mouse;
        const auto gestures = ui_.gestures;
        const bool modal = history_.open;
        if (modal) {
            ui_.mouse = {};
            ui_.gestures = {};
        }
        if (window && window->isKeyPressed(SDL_SCANCODE_F10)) {
            style_.toggleSafe(ui_, panels_);
            sceneMouse_.cancel();
            field_.clear();
            report({}, style_.safe() ? "Default layout   /   F10 to resume Lua" : "Lua layout enabled");
        }
        if (window && !play_.playing() && window->isKeyPressed(SDL_SCANCODE_F9)) {
            if (!style_.safe())
                style_.toggleSafe(ui_, panels_);
            openStyle();
        }
        auto events = input_.take();
        console_.begin(modal || ui_.mouse.pressed);
        bool typing = console_.focused() || closingHistory;
        if (console_.focused()) {
            auto command = console_.events(events);
            if (!command.empty())
                pendingCommand_ = std::move(command);
        }
        if (!pendingCommand_.empty())
            execute(std::exchange(pendingCommand_, {}), window);
        output_.flush();
        bool customInput = field_ == "LuaField";
        if (customInput && window && !modal && !typing)
            keyboard(*window);
        auto now = std::chrono::steady_clock::now();
        bool refresh = now >= refreshAt_ && !testing_;
        EditorFrame frame(document_, components_, script_, ui_, play_, runtime_, window);
        if (refresh) {
            refreshAt_ = now + std::chrono::milliseconds(180);
            if (!style_.safe())
                style_.refresh(script_.document(), frame);
        }
        bool custom = style_.enabled() && layout(frame, dt);
        if (!custom)
            panels_.update(ui_, script_.active, script_.wide, window != nullptr);
        auto scene = custom ? frame.pane("Scene") : nativeView();
        bool header = !custom || frame.drawing.sceneHeader;
        int head = header ? 31 : 0;
        bool visible = scene.w >= 40 && scene.h >= head + 30;
        if (play_.playing() || asset_.active() || DialogueGraph::editing(script_) || !visible || (custom ? frame.flags.dragging : panels_.resizing()) ||
            dragging_ || transform_.dragging()) {
            sceneMouse_.cancel();
            navigation_ = {};
        } else {
            Box area{scene.x + 2, scene.y + head, scene.w - 4, scene.h - head - 4};
            navigation_ = sceneMouse_.read(ui_, area, document_.edit.scene().spatial(), window, dt);
        }
        const bool graphActive = visible && !play_.playing() && DialogueGraph::editing(script_);
        if (!graphActive || ui_.mouse.pressed || typing || modal || customInput) graph_.blur();
        if (!typing && !modal && !navigation_.moving() && !customInput && field_ != "LuaField") {
            if (script_.active) {
                for (const auto& event : events) {
                    const auto& key=event.key;
                    if ((key.mod & SDL_KMOD_CTRL) && !key.repeat) {
                        if (key.scancode==SDL_SCANCODE_W) { script_.hide(); break; }
                        if (key.scancode==SDL_SCANCODE_TAB) { script_.cycle(key.mod & SDL_KMOD_SHIFT); break; }
                        if (key.scancode==SDL_SCANCODE_S && (key.mod & SDL_KMOD_SHIFT)) { save(); break; }
                        if (key.scancode==SDL_SCANCODE_P) { togglePlay(); break; }
                        if (key.scancode==SDL_SCANCODE_B && !build_.running()) { build(); break; }
                    }
                    if (!graphActive || !graph_.handle(script_, event)) script_.input(event);
                }
            } else if (window)
                keyboard(*window);
        }
        if (script_.active && ui_.mouse.pressed && !script_.press()) ui_.mouse.pressed = false;
        if (custom) {
            auto box = frame.pane("Toolbar");
            ui_.region(box, 0, 0, box.w, box.h, [&] { toolbar(); });
        } else
            toolbar();
        if (!wasPlaying && !play_.playing() && page != document_.edit.page)
            resetView();
        if (play_.playing() && document_.edit.page != play_.scene()) {
            document_.edit.page = play_.scene();
            select(-1);
        }
        if (custom) {
            auto h = frame.pane("Hierarchy");
            ui_.region(h, 0, 40, h.w, h.h + 63, [&] { hierarchy(h.w, h.h + 40); });
            auto p = frame.pane("Project");
            ui_.region(p, 0, 2, p.w, p.h + 25, [&] { project(p.w, 0); });
        } else {
            hierarchy(panels_.left, panels_.bottom);
            project(panels_.left, panels_.bottom);
        }
        styled_ = false;
        if (materialVersion_ != document_.history().head()) {
            materialVersion_ = document_.history().head();
            spriteLibrary_.clear();
            previewFailed_ = false;
            refresh = true;
        }
        navigation_.focus |= std::exchange(focusRequested_, false);
        const bool editing3D = visible && !play_.playing() && !graphActive && !asset_.active() &&
                               document_.edit.scene().spatial();
        if (!editing3D) {
            sceneView_.release();
            if (!asset_.active() || asset_.image()) tiles_.release();
        }
        if (visible) {
            if (auto status = viewport(scene, header); !status)
                return status;
            if (!play_.playing() && !asset_.active() && !DialogueGraph::editing(script_) && previewEnabled_) {
                if (refresh)
                    preview_.refresh(document_.edit.scene(), script_.document(), view_);
                preview_.draw(runtime_.draw(), view_, [&](const char*) {
                    if (!previewFailed_ && !build_.running()) {
                        styled_ = true;
                        return true;
                    }
                    return false;
                });
            }
        } else {
            view_ = {0, 0, 1, 1};
            scale_ = 1;
            if (play_.playing())
                play_.view({0, 0, 1, 1});
        }
        if (custom) {
            controls(frame);
            auto i = frame.pane("Inspector");
            ui_.region(i, panels_.right, 40, panels_.right + i.w, i.h + 63, [&] { inspector(); });
            showConsole(frame.pane("Console"), false);
            showConsole(frame.pane("Output"), true);
            auto historyBox = frame.pane("History");
            history_.draw(ui_, historyBox, document_, script_, !play_.playing(), [&] { restoreHistory(); });
            auto s = frame.pane("StatusBar");
            const bool overScene = ui_.hover(scene);
            ui_.region(s, 0, 0, s.w, 22, [&] { statusBar(overScene); });
        } else {
            inspector();
            console(panels_.left + 2, panels_.bottom + 2, panels_.right - panels_.left - 4);
            statusBar(ui_.hover(scene));
            panels_.draw(ui_);
        }
        if (!play_.playing() && !modal && !build_.running()) {
            for (const auto& path:ui_.gestures.files)
                dropAsset(std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()),path.size())), visible && ui_.hover(view_));
            drop_.update(ui_,view_,[&](const auto& path){dropAsset(path,true);});
            if (!ui_.mouse.down && !pendingPreview_.empty()) {
                auto path = std::exchange(pendingPreview_, {});
                if (!ui_.hover(view_)) previewAsset(path);
            }
        }
        console_.finish();
        diagnostic(console_.takeDiagnostic());
        input_.listen(window && (console_.focused() || script_.active));
        auto changed = [&](std::string& previous, const std::string& value, Output::Level level) {
            if (value == previous)
                return;
            previous = value;
            if (!value.empty())
                output_.post(Output::Editor, value, level);
        };
        changed(styleError_, style_.error, Output::Error);
        changed(previewError_, preview_.error, Output::Error);
        changed(scriptInfo_, script_.info, Output::Info);
        style_.finish(frame);
        if (modal && history_.open) {
            ui_.mouse = pointer;
            ui_.gestures = gestures;
            int w = std::min(ui_.width - 16, 520), h = std::min(ui_.height - 70, 506);
            Box box{(ui_.width - w) / 2, (ui_.height - h) / 2, w, h};
            history_.draw(ui_, box, document_, script_, !play_.playing(), [&] { restoreHistory(); }, true);
            if (ui_.mouse.pressed && !ui_.hover(box))
                history_.open = false;
        }
        if (!style_.error.empty() && !style_.safe()) {
            ui_.fill({0, ui_.height - 22, ui_.width, 22}, 0x522523);
            ui_.text({8, ui_.height - 22, ui_.width - 16, 22},
                     "F9  Editor UI   F10  Default    " + style_.error, 0xffd1c6);
        }
        if (auto result = ui_.finish(); !result)
            return result;
        Camera2D camera{-view_.x / scale_, -view_.y / scale_, scale_};
        if (window && camera != camera_) {
            if (auto result = window->setCamera(camera.x, camera.y, camera.zoom); !result)
                return result;
            camera_ = camera;
        }
        auto result = play_.tick(runtime_);
        if (!result && (play_.playing() || styled_)) {
            if (play_.playing())
                stop();
            asset_.close();
            previewFailed_ = true;
            report(std::move(result), {});
            return {};
        }
        return result;
    }

    Status checkHierarchy(const std::filesystem::path& file) {
        Document doc(file);
        doc.catalog = document_.catalog;
        auto run = [&](const std::string& body) -> Status {
            EditorFrame f(doc, components_, script_, ui_, play_, runtime_, nullptr);
            if (auto status = EditorStyle::checkFrame("function Draw(editor) " + body + " end", f); !status)
                return status;
            return f.commit([](int) {});
        };
        if (auto status = run(R"lua(
            editor:newObject("Child").x=104
            editor:newObject("Root").x=80
            editor:newObject("Leaf",1).x=128
            editor:setParent(1,2)
            assert(editor:object(2).childCount==1 and editor:childAt(1,2)==1)
            assert(editor:object(1).parent==2 and editor:object(3).parent==1)
        )lua");
            !status)
            return status;
        const auto original = doc.history().head();
        if (run("editor:setParent(2,3)") || run("editor:setParent(1,1)") || doc.history().head() != original)
            return fail("Cycle accepted");
        if (auto result = run("editor:object(2).x=95 editor:object(2).name='Child'"); !result)
            return result;
        if (doc.edit.scene().objects[2].x != 143)
            return fail("Descendant translation");
        doc.undo();
        if (doc.edit.scene().objects[2].x != 128)
            return fail("Hierarchy undo");
        doc.undo(true);
        if (auto result = doc.save(); !result)
            return result;
        if (auto result = doc.load(); !result)
            return result;
        auto& scene = doc.edit.scene();
        if (scene.branch(1) != std::vector<int>{1, 0, 2})
            return fail("Hierarchy persistence");
        auto copy = scene;
        int clone = copy.duplicate(1);
        if (clone != 3 || copy.branch(clone) != std::vector<int>{3, 4, 5} || copy.objects[5].x != 151)
            return fail("Hierarchy copy");
        copy.erase(0);
        if (copy.objects[1].parent != copy.objects[0].id || copy.objects[1].x != 143)
            return fail("Deleting a parent changed its child");
        auto broken = doc.edit.data;
        auto& child = broken.scenes.front().objects.front();
        child.parent = 999;
        if (broken.validate(doc.catalog))
            return fail("Orphan accepted");
        child.parent = scene.objects[2].id;
        if (broken.validate(doc.catalog))
            return fail("Cycle in file accepted");
        child.id = scene.objects[1].id;
        child.parent = 0;
        if (broken.validate(doc.catalog))
            return fail("Duplicate object id accepted");
        if (auto result = play_.play(runtime_, doc.edit); !result)
            return result;
        auto* root = play_.object(runtime_, 1);
        auto* leaf = play_.object(runtime_, 2);
        if (!root || !leaf)
            return fail("Missing child instance");
        root->transform().position.x += 8;
        if (auto status = play_.tick(runtime_); !status)
            return status;
        if (leaf->transform().position.x != 151)
            return fail("Play hierarchy translation");
        if (auto result = play_.stop(runtime_); !result)
            return result;
        ui_.reset();
        if (scene.objects[2].x != 143)
            return fail("Play leaked hierarchy edits");
        auto spatial = Scene{"3D", {}};
        spatial.append(EditorFrame::defaultObject(true, 0));
        spatial.append(EditorFrame::defaultObject(true, 1), 0);
        spatial.objects[1].x = 100;
        auto next = spatial;
        next.objects[0].rz = 90;
        next.objects[0].width = 200;
        if (auto result = next.propagate(spatial); !result)
            return result;
        auto& moved = next.objects[1];
        if (moved.x != 0 || moved.y != 200 || moved.rz != 90 || moved.width != 100 || std::abs(moved.scaleX - 2.f) > 1e-5f)
            return fail("3D hierarchy transform");
        int units{};
        spatial.unitScale = 2.5;
        if (!spatial.stored(3.75, units) || units != 150 || spatial.display(units) != 3.75 ||
            spatial.objects.front().placement().transform().scale.z != 1.f)
            return fail("3D scene units");
        doc.edit.index = 1;
        doc.edit.object()->material = "materials/check.mat";
        if (auto result = Origin::create(doc); !result)
            return result;
        const auto name = doc.edit.object()->origin;
        auto check = [&]() -> Status {
            doc.edit.data.scenes.push_back({"Second", {}});
            doc.edit.page = 1;
            if (auto result = Origin::insert(doc, name); !result)
                return result;
            doc.edit.object()->material = "materials/changed.mat";
            doc.edit.scene().move(doc.edit.scene().branch(doc.edit.index), 10, 0);
            if (auto result = Origin::apply(doc); !result)
                return result;
            auto matches = [&] {
                auto& first = doc.edit.data.scenes.front();
                return first.objects[1].material == "materials/changed.mat" &&
                       first.objects[2].x == 143 && first.objects[1].x == 95 &&
                       doc.edit.scene().objects[0].x == 105;
            };
            if (!matches())
                return fail("Origin overrides");
            doc.undo();
            if (matches())
                return fail("Origin undo");
            doc.undo(true);
            if (!matches())
                return fail("Origin redo");
            if (auto result = doc.save(); !result)
                return result;
            if (auto result = doc.load(); !result)
                return result;
            doc.edit.index = 1;
            if (auto result = Origin::insert(doc, name, true); !result)
                return result;
            if (doc.edit.object()->material != "materials/changed.mat" || doc.edit.scene().branch(1).size() != 3)
                return fail("Origin persistence");
            return {};
        }();
        std::error_code ec;
        std::filesystem::remove(doc.originFile(name), ec);
        std::filesystem::remove(doc.originFile(name).parent_path(), ec);
        return check;
    }
    Status checkWorkspace() {
        Document doc({});
        doc.catalog = document_.catalog;
        auto frame = [&] { return EditorFrame(doc, components_, script_, ui_, play_, runtime_, nullptr); };
        Output logs;
        ConsolePanel panel(logs);
        Commands repl(logs, panel);
        auto submit = [&](const std::string& code) {
            auto edit = frame();
            return repl.execute(code, edit, [&](auto& f) -> Status {
                if (auto result = f.commit([](int) {}); !result)
                    return result;
                for (auto& [kind, arg] : f.requests)
                    if (kind == "log")
                        logs.post(Output::Console, arg);
                return {};
            });
        };
        if (auto result = submit("lua state.n=6"); !result)
            return result;
        if (auto result = submit("=state.n*7"); !result)
            return result;
        logs.flush();
        if (logs.lines.empty() || !logs.lines.back().text.starts_with("42"))
            return fail("Lua command result");
        if (submit("editor:newObject('bad') error('test')") || doc.edit.object())
            return fail("Console rollback");
        Output::Stream stream(logs, Output::Build);
        stream.append("err", 3);
        stream.append("or: x\r\ny", 8);
        stream.finish();
        logs.flush();
        if (logs.lines.size() < 2 || logs.lines.back().text != "y" ||
            logs.lines[logs.lines.size() - 2].level != Output::Error)
            return fail("Compiler stream parse");
        logs.clear();
        doc.edit.scene().objects.resize(400);
        if (auto result = submit("objects"); !result)
            return result;
        doc.edit.scene().objects.clear();
        logs.flush();
        if (logs.lines.size() != 401)
            return fail("Console object list");
        auto initial = frame();
        auto layout = readDocumentFile(EditorStyle::initial);
        if (!layout)
            return fail(layout.error());
        if (auto status = EditorStyle::checkFrame(*layout, initial); !status)
            return status;
        auto sample = readDocumentFile(EditorStyle::examplePath);
        if (!sample)
            return fail(sample.error());
        auto test = frame();
        if (auto status = EditorStyle::checkFrame(*sample, test); !status)
            return status;
        if (initial.pane("Scene").w <= 0 || initial.pane("Inspector").w != 300 ||
            initial.pane("Hierarchy").w != 270)
            return fail("Default Lua layout failed");
        auto run = [&](const std::string& body) -> Status {
            auto f = frame();
            auto status = EditorStyle::checkFrame("function Draw(editor,w,h) " + body + " end", f);
            if (!status)
                return status;
            return f.commit([](int) {});
        };
        if (auto status = run(R"lua(
            local actor=editor:newObject("Test")
            actor.x=125
            local hp=editor:addComponent("Health")
            hp.hp=21
            assert(editor:componentAt(1)=="Health")
            assert(editor:fieldAt(hp,1)=="hp")
            assert(editor:object().name=="Test")
            editor:describe("Set up")
            editor:panel("Inspector",0,0,w/2,h)
            editor:panel("Scene",w/2,0,w/2,h,false)
        )lua");
            !status)
            return status;
        auto base = doc.history().head();
        if (doc.history().size() != 2 || !doc.edit.object() || doc.edit.object()->x != 125 ||
            doc.edit.object()->components.front().fields.front().value != 21)
            return fail("Lua edit transaction failed");
        if (run("editor:object().x=600") || doc.history().head() != base || doc.edit.object()->x != 125)
            return fail("Invalid Lua edit applied");
        if (run("editor:object().x=21 error('stop')") || doc.edit.object()->x != 125)
            return fail("Lua rollback failed");
        if (auto status = run("editor:object().x=11"); !status)
            return status;
        auto left = doc.history().head();
        doc.undo();
        if (auto status = run("editor:removeComponent('Health')"); !status)
            return status;
        auto right = doc.history().head();
        doc.checkout(left);
        if (doc.edit.object()->x != 11 || doc.edit.object()->components.empty())
            return fail("Scene branch lost");
        doc.undo();
        doc.undo(true);
        if (doc.history().head() != left)
            return fail("Wrong redo path");
        doc.checkout(right);
        if (!doc.edit.object()->components.empty() || doc.edit.object()->x != 125)
            return fail("Wrong scene version");
        if (auto status = run(
                "local h=editor:history() assert(#h==4 and h[3].parent==h[4].parent and h.head==h[4].id)");
            !status)
            return status;
        doc.checkout(doc.history().saved());
        if (doc.dirty || doc.edit.object())
            return fail("Saved scene mark lost");
        for (int i = 0; i < 80; ++i) {
            doc.store();
            doc.edit.scene().name = std::to_string(i);
        }
        for (int i = 0; i < 80; ++i)
            doc.undo();
        if (doc.history().size() != 65 || doc.edit.scene().name != "15")
            return fail("Scene undo limit");
        UndoTree<int, 3> small;
        small.append("A");
        small.append("B");
        small.append("C");
        auto tip = small.head();
        small.visit(small.target(false), [](int, bool) {});
        small.append("D");
        if (!small.contains(tip))
            return fail("Recent branch lost at history limit");
        CodeDocument code;
        code.replace("abc");
        code.move(1);
        code.replace("12");
        left = code.history().head();
        code.undo();
        code.move(1);
        code.move(3, true);
        code.replace("new");
        right = code.history().head();
        code.checkout(left);
        if (code.text != "a12bc")
            return fail("Code branch lost");
        code.checkout(right);
        if (code.text != "anew")
            return fail("Wrong code branch");
        for (int i = 0; i < 300; ++i)
            code.replace("X");
        for (int i = 0; i < 300; ++i)
            code.undo();
        if (code.text != "anew" + std::string(44, 'X'))
            return fail("Code undo limit");
        return {};
    }
    Status checkNavigation(bool spatial) {
        auto gesture = [&](float x, float y, MouseFrame input, bool click = false) {
            ui_.begin(nullptr);
            ui_.mouse = {.x = x, .y = y, .pressed = click, .inside = true};
            ui_.gestures = input;
            return drawFrame(nullptr);
        };
        if (auto status = gesture(0, 0, {}); !status)
            return status;
        const float cx = view_.x + view_.w * .5f, cy = view_.y + view_.h * .5f;
        if (auto status = gesture(cx, cy, {.wheel = 3, .wheelX = cx, .wheelY = cy}); !status)
            return status;
        if (spatial) {
            if (auto status =
                    gesture(cx - 60, cy + 32,
                            {.pressX = cx, .pressY = cy, .pressed = SDL_BUTTON_LMASK, .alt = true}, true);
                !status)
                return status;
            if (document_.edit.index != -1)
                return fail("Orbit selected an object");
        } else if (canvas_.zoom <= 1)
            return fail("Canvas did not zoom");
        const float shift = std::min(80.f, view_.w * .18f);
        if (auto status = gesture(cx + shift, cy, {.pressX = cx, .pressY = cy, .pressed = SDL_BUTTON_MMASK});
            !status)
            return status;
        if (auto status = gesture(cx + shift, cy, {}, true); !status)
            return status;
        if (document_.edit.index != (spatial ? 1 : 0) || document_.dirty)
            return fail("Picking after navigation failed");
        if (auto status = gesture(40, 105, {.twice = true}, true); !status)
            return status;
        if (spatial) {
            if (document_.edit.index != 0 || document_.edit.object()->z != 500)
                return fail("Navigation modified Main Camera");
        } else if (canvas_.x != 160 || canvas_.y != 120 || canvas_.zoom <= 1)
            return fail("Hierarchy focus failed");
        resetView();
        select(-1);
        return frame();
    }

  public:
    Workspace(Runtime& runtime, std::filesystem::path path, PlayModules& modules)
        : runtime_(runtime), document_(std::move(path)), modules_(modules), play_(modules,ALPHA_PROJECT_ROOT "/assets"), ui_(runtime) {}
    ~Workspace() {
        if (play_.playing())
            (void)play_.stop(runtime_);
    }
    void capture() {
        output_.start();
        standard_.start(output_, 1);
        errors_.start(output_, 2);
    }
    Status reloadModule() {
        auto api = modules_.load();
        if (!api)
            return fail(api.error());
        document_.catalog = *api;
        components_.refresh(**api, document_);
        return {};
    }
    Status start() {
        if (auto result = reloadModule(); !result)
            return result;
        report(document_.load(), "Ready");
        return play_.initialize(runtime_);
    }
    Status frame(float dt = 1.f / 60) {
        auto window = runtime_.windows().main();
        auto* main = window ? &*window : nullptr;
        ui_.begin(main);
        return drawFrame(main, dt);
    }
    Status checkScenes() {
        if (auto result = document_.load(); !result)
            return result;
        auto& edit = document_.edit;
        for (unsigned i = 0; i < edit.data.scenes.size(); ++i) {
            edit.page = int(i);
            if (auto result = play_.play(runtime_, edit); !result)
                return result;
            play_.view({0, 0, 1280, 800});
            for (int step = 0; step < 6; ++step) {
                play_.paused = step == 3 || step == 4;
                play_.step = step == 4;
                if (auto result = play_.tick(runtime_); !result)
                    return result;
            }
            if (auto result = play_.stop(runtime_); !result)
                return result;
        }
        return {};
    }

    Status checkSceneFiles(const std::filesystem::path& dir) {
        auto index = dir / "scenes.json";
        Document doc(index);
        doc.edit.data.scenes = {{"A", {}}, {"a", {}}};
        if (doc.save() || std::filesystem::exists(dir / "scenes/A.json"))
            return fail("Case collision accepted");
        doc.edit.data.scenes = {{"А", {}}, {"scene-d090", {}}};
        if (doc.save() || std::filesystem::exists(dir / "scenes/scene-d090.json"))
            return fail("Escaped scene collision accepted");
        doc.edit.data.scenes = {{"A", {}}, {"B", {}}};
        if (auto result = doc.save(); !result) return result;
        if (auto result = doc.load(); !result) return result;
        auto b = dir / "scenes/B.json";
        auto first = readDocumentFile(index), second = readDocumentFile(b);
        if (!first || !second || !first->contains("scenes/A.json") || first->contains("objects"))
            return fail("Expected references in scene index");
        auto concurrent = *second + "\n";
        if (auto result = writeDocumentFile(b, concurrent); !result) return result;
        doc.edit.data.scenes[0].unitScale = 2;
        if (auto result = doc.save(); !result) return result;
        if (readDocumentFile(index) != first || readDocumentFile(b).value_or("") != concurrent)
            return fail("Saving touched unrelated scene files");
        doc.edit.data.scenes[1].unitScale = 3;
        if (doc.save()) return fail("Overwrote concurrent changes");
        if (auto result = doc.load(); !result) return result;
        if (doc.edit.data.scenes[0].unitScale != 2) return fail("Lost scene changes");
        doc.edit.data.scenes.pop_back();
        if (auto result = doc.save(); !result) return result;
        doc.edit.data.scenes.push_back({"B", {}});
        if (auto result = doc.save(); !result) return result;
        if (!std::filesystem::exists(dir / "scenes/B-2.json") || readDocumentFile(b).value_or("") != concurrent)
            return fail("Overwrote a detached scene");
        if (auto result = writeDocumentFile(index, R"({"scenes":[{"name":"Old","objects":[]}]})"); !result)
            return result;
        if (doc.load()) return fail("Inline scene accepted");
        if (auto result = writeDocumentFile(index, R"({"scenes":["scenes/../A.json"]})"); !result)
            return result;
        if (doc.load()) return fail("Unsafe scene reference accepted");
        return {};
    }

    Status check(const std::filesystem::path& file) {
        testing_ = true;
        constexpr int playStop = -60, pause = 0, step = 60;
        auto click = [&](int x, int y) -> Status {
            auto window = runtime_.windows().main();
            auto* main = window ? &*window : nullptr;
            ui_.begin(main);
            ui_.mouse.x = x;
            ui_.mouse.y = y;
            ui_.mouse.inside = ui_.mouse.pressed = true;
            if (!main && !field_.empty())
                commit();
            if (auto result = drawFrame(main); !result)
                return result;
            if (error_)
                return fail(message_);
            return {};
        };
        auto clickToolbar = [&](int offset, bool expectedPlaying) -> Status {
            if (auto status = click(ui_.width / 2 + offset, 19); !status)
                return status;
            if (play_.playing() != expectedPlaying)
                return fail("Unexpected play state after toolbar click");
            return {};
        };
        ui_.begin(nullptr);
        if (auto status = checkSceneFiles(file.parent_path() / "hierarchy" / "merge"); !status)
            return status;
        if (auto status = checkHierarchy(file.parent_path() / "hierarchy" / "scenes.json"); !status)
            return status;
        if (auto result = checkWorkspace(); !result)
            return result;
        if (auto result = EditorStyle::check(); !result)
            return result;
        if (auto result = ScenePreview::check(); !result)
            return result;
        if (auto* src = components_.find("Health"); !src || src->path != "cmake/SceneComponents.hpp")
            return fail("Cannot locate Health source");
        if (auto status = PanelLayout::check(ui_); !status)
            return status;
        if (auto result = AssetDrop::check(file.parent_path() / "hierarchy" / "models"); !result)
            return result;
        if (auto result = PreviewTiles::check(); !result) return result;
        if (auto result = SpriteEditor::check(file.parent_path() / "hierarchy" / "sprites"); !result)
            return result;
        {
            auto folder = file.parent_path() / "hierarchy";
            AssetPreview preview;
            for (auto fileName : {"models/sample.obj","models/sample.mtl"}) {
                if (auto result = preview.open(runtime_,folder / fileName,folder); !result) return result;
                for (int i = 0; i < 2; ++i) {
                    runtime_.draw().begin();
                    ui_.begin(nullptr);
                    if (auto result = preview.draw(runtime_,ui_,{10,20,360,300},tiles_); !result) return result;
                    if (runtime_.draw().frame().count < 2) return fail("Empty mesh preview");
                }
                preview.close();
                if (preview.active()) return fail("Cannot leave preview");
            }
            runtime_.draw().begin();
            ui_.begin(nullptr);
        }
        if (auto result = TransformTool::check(file.parent_path() / "hierarchy" / "transforms" / "scenes.json"); !result)
            return result;
        if (auto result = DialogueGraph::check(file.parent_path() / "hierarchy" / "graph"); !result)
            return result;
        if (auto result = script_.check(file); !result)
            return result;
        if (auto result = frame(); !result)
            return result;
        addObject();
        auto attach = [&](const char* name) -> Status {
            if (auto result = click(ui_.width - 77, 53); !result)
                return result;
            draft_ = name;
            return click(ui_.width - 95, 233);
        };
        if (auto result = attach("hEaLtH"); !result)
            return result;
        auto& added = document_.edit.object()->components;
        if (added.size() != 1 || added[0].type != "Health" || added[0].fields.size() != 1 ||
            added[0].fields[0].value != 100)
            return fail("Add Component failed");
        if (auto result = click(ui_.width - 119, 257); !result)
            return result;
        if (!script_.active || script_.document().path.filename() != "SceneComponents.hpp")
            return fail("Cannot open component source");
        script_.hide();
        script_.scripts = false;
        if (auto result = frame(); !result)
            return result;
        if (auto result = click(ui_.width - 64, 225); !result)
            return result;
        draft_ = "75";
        commit();
        if (error_)
            return fail(message_);
        if (auto result = click(ui_.width - 48, 197); !result)
            return result;
        if (!document_.edit.object()->components.empty())
            return fail("Remove Component failed");
        document_.undo();
        document_.undo(true);
        if (!document_.edit.object()->components.empty())
            return fail("Redo Component failed");
        document_.undo();
        if (auto result = document_.save(); !result)
            return result;
        if (auto result = document_.load(); !result)
            return result;
        if (document_.edit.scene().objects.size() != 1)
            return fail("Editor round trip failed");
        if (auto status = checkNavigation(false); !status)
            return status;
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        auto* block = play_.object(runtime_, 0);
        auto* health = block ? block->getComponent<Gameplay::Components::Health>() : nullptr;
        if (!health || health->hp != 75)
            return fail("Component round trip failed");
        health->hp = 7;
        if (auto result = clickToolbar(pause, true); !result)
            return result;
        if (play_.frames != 1)
            return fail("Pause failed");
        if (auto result = clickToolbar(step, true); !result)
            return result;
        if (play_.frames != 2)
            return fail("Step failed");
        if (auto result = clickToolbar(playStop, false); !result)
            return result;
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        if (play_.paused || play_.frames != 1)
            return fail("Restart failed");
        block = play_.object(runtime_, 0);
        health = block ? block->getComponent<Gameplay::Components::Health>() : nullptr;
        if (!health || health->hp != 75)
            return fail("Play modified the scene component");
        if (auto result = clickToolbar(playStop, false); !result)
            return result;
        document_.edit.scene().objects.clear();
        document_.edit.scene().append({"Main Camera", "Camera", 0, 0, 60, 100, "#cccccc", 500});
        addObject();
        if (auto result = attach("spin"); !result)
            return result;
        if (auto result = document_.save(); !result)
            return result;
        if (auto result = document_.load(); !result)
            return result;
        if (auto result = checkNavigation(true); !result)
            return result;
        ui_.mouse.x = view_.x + view_.w / 2;
        ui_.mouse.y = view_.y + view_.h / 2;
        ui_.mouse.inside = ui_.mouse.pressed = true;
        if (auto result = viewport(); !result)
            return result;
        if (document_.edit.index != 1)
            return fail("3D picking failed");
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        auto* cube = play_.object(runtime_, 1);
        if (!cube)
            return fail("Missing 3D instance");
        if (cube->transform().rotation.y <= 0)
            return fail("Spin component did not run");
        cube->transform().position.x = 2;
        if (auto result = frame(); !result)
            return result;
        if (!play_.playing())
            return fail(message_);
        if (auto result = clickToolbar(playStop, false); !result)
            return result;
        if (!document_.edit.object() || document_.edit.object()->x != 0)
            return fail("Stop failed");
        return frame();
    }
};
}
