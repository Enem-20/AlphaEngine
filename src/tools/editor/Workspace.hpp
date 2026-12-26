#pragma once
#include "EditorProject.hpp"

#include "SceneView.hpp"
#include "ScenePreview.hpp"
#include "CanvasView.hpp"
#include "InspectorEdit.hpp"
#include "InspectorNumberDrag.hpp"
#include "AssetPreview.hpp"
#include "AssetOpening.hpp"
#include "ScriptInspector.hpp"
#include "DialoguePreview.hpp"
#include "DialogueGraph.hpp"
#include "Build.hpp"
#include "CanvasConversion.hpp"
#include "PanelLayout.hpp"
#include "ComponentInspector.hpp"
#include "Creator.hpp"
#include "EditorStyle.hpp"
#include "HistoryPanel.hpp"
#include "Commands.hpp"
#include "TerminalPanel.hpp"
#include "ObjectTree.hpp"
#include "FileTree.hpp"
#include "ProjectSearch.hpp"
#include "OriginStage.hpp"
#include "WidgetStage.hpp"
#include "SceneEdits.hpp"
#include "FieldInput.hpp"
#include <set>

namespace Editor {

class Workspace {
    friend struct WorkspaceChecks;
    Runtime& runtime_;
    PlayModules::Lease catalog_;
    Document document_;
    SceneEdits edits_{document_};
    PlayModules& modules_;
    PlaySession play_;
    Surface ui_;
    SceneView sceneView_;
    TransformTool transform_;
    AssetPreview asset_;
    PreviewTiles tiles_;
    std::filesystem::path pendingPreview_;
    SceneMouse sceneMouse_;
    CanvasView canvasView_{document_, ui_, transform_};
    Navigation navigation_;
    void resetView() {
        transform_.cancel();
        sceneMouse_.cancel();
        navigation_ = {};
        canvasView_.canvas = {};
        sceneView_.reset();
    }
    ScriptInspector script_;
    DialoguePreview dialogue_;
    DialogueGraph graph_;
    Output output_;
    StreamCapture standard_, errors_;
    Build build_{output_};
    CanvasConversion conversion_;
    TextInput input_;
    ConsolePanel console_{output_};
    TerminalPanel terminal_;
    Commands commands_{output_, console_};
    std::string pendingCommand_, styleError_, previewError_, scriptInfo_;
    bool outputTab_{}, terminalTab_{}, dockedTerminal_{};
    Creator creator_;
    EditorStyle style_;
    HistoryPanel history_;
    void restoreHistory() {
        closeStages();
        asset_.close();
        tree_.reset();
        refreshAt_ = {};
        field_.clear();
        canvasView_.cancel();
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
    bool componentView_{};
    bool testing_{}, playAfterBuild_{}, focusRequested_{};
    int savedPage_{}, savedIndex_{};
    void restoreSelection() {
        document_.edit.page = savedPage_;
        select(savedIndex_);
    }
    std::string message_{"Ready"}, field_, draft_, originalField_, originalDraft_;
    std::optional<InspectorField> focusedField_;
    bool canvasSelected_{};
    int offset_{};
    ObjectTree tree_;
    FileTree files_;
    ProjectFinder finder_;
    std::unique_ptr<OriginStage> origin_;
    std::unique_ptr<WidgetStage> widgets_;
    StageField* stageField() { return widgets_ ? &widgets_->field : origin_ ? &origin_->field : nullptr; }
    void syncOrigin() {
        if (origin_)
            if (auto result = origin_->sync(document_); !result) report(std::move(result), {});
    }
    bool inspecting() const { return widgets_ || origin_; }
    void closeStages() {
        if (origin_ && origin_->blocked()) return;
        widgets_.reset();
        origin_.reset();
        preview_.clearSelection();
    }
    void inspectUI(PreviewSource source, int ordinal = -1) {
        if (!script_.finishField()) return;
        if (!script_.active || script_.document().path != source.path) script_.browse(source.path);
        if (!script_.active || script_.document().path != source.path) return;
        auto next = std::make_unique<WidgetStage>();
        if (auto status = next->open(std::move(source), script_.document(), view_, ordinal); !status) {
            report(std::move(status), {});
            return;
        }
        sceneMouse_.cancel();
        script_.hide();
        next->bind([this](const auto& code) {
            script_.replaceAll(code);
            refreshAt_ = {};
        });
        widgets_ = std::move(next);
    }
    void inspectOrigin(const std::string& name) {
        if (origin_ && origin_->blocked()) return;
        script_.hide();
        if (script_.active) return;
        auto next = std::make_unique<OriginStage>(ui_);
        if (auto status = next->open(document_, name); !status) {
            report(std::move(status), {});
            return;
        }
        closeStages();
        origin_ = std::move(next);
        sceneMouse_.cancel();
        creator_.active = false;
        field_.clear();
        components_.reset();
    }
    bool error_{}, grid_{true}, snap_{};
    PanelLayout panels_;
    ComponentInspector components_;
    InspectorNumberDrag numberDrag_;
    bool numberHover_{};
    Box view_{};
    float scale_{};
    static constexpr unsigned panel = 0x383838, border = 0x1b1b1b, dim = 0xaaaaaa, blue = 0x467dae;

    void report(Status status, std::string text) {
        error_ = !status;
        message_ = status ? std::move(text) : std::move(status).error();
        output_.post(Output::Editor, message_, error_ ? Output::Error : Output::Info);
    }
    void selectionChanged(std::vector<int> indices, int active, int anchor = -1) {
        asset_.close();
        transform_.cancel();
        closeStages();
        creator_.active = false;
        script_.hide();
        components_.reset();
        document_.edit.select(std::move(indices), active, anchor);
        field_.clear();
        canvasView_.cancel();
    }
    void select(int index) {
        selectionChanged(index < 0 ? std::vector<int>{} : std::vector<int>{index}, index, index);
    }
    void select(int index, bool control, bool shift, const std::vector<int>& order) {
        if (index < 0) {
            if (!control && !shift)
                select(-1);
            return;
        }
        auto current = document_.edit.selection();
        const int anchor = document_.edit.anchorId
                               ? document_.edit.scene().indexOf(document_.edit.anchorId)
                               : document_.edit.index;
        if (shift) {
            std::vector<int> range;
            auto first = std::ranges::find(order, anchor < 0 ? index : anchor);
            auto last = std::ranges::find(order, index);
            if (first == order.end() || last == order.end()) {
                range.push_back(index);
            } else {
                if (first > last)
                    std::swap(first, last);
                for (auto item = first; item <= last; ++item)
                    range.push_back(*item);
            }
            if (control)
                for (int item : current)
                    if (std::ranges::find(range, item) == range.end())
                        range.push_back(item);
            selectionChanged(std::move(range), index, anchor < 0 ? index : anchor);
            return;
        }
        if (control) {
            auto found = std::ranges::find(current, index);
            if (found == current.end())
                current.push_back(index);
            else
                current.erase(found);
            const int active = std::ranges::find(current, index) != current.end()
                                   ? index
                                   : current.empty() ? -1 : current.back();
            selectionChanged(std::move(current), active, index);
            return;
        }
        if (document_.edit.selected(index)) {
            selectionChanged(std::move(current), index, anchor < 0 ? index : anchor);
            return;
        }
        select(index);
    }
    void select(int index, bool toggle) {
        select(index, toggle, false, {});
    }
    void selectGroup(std::vector<int> indices, int active, int anchor = -1) {
        selectionChanged(std::move(indices), active, anchor);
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
                    auto source = readDocumentFile(Editor::project.root / "src/scripts/lua" / path);
                    auto asset = readDocumentFile(Editor::project.build / "bin/assets" / path);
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
        auto result = reloadModule();
        if (result) result = play_.play(runtime_, document_.edit.data, document_.edit.page);
        if (!result && play_.playing())
            stop();
        report(std::move(result), "Playing");
    }
    void addObject(bool child = false) { select(edits_.addObject(child)); }
    void reparent(int child, int parent) {
        auto changed = edits_.reparent(child, parent);
        if (!changed) report(fail(changed.error()), {});
        else if (*changed) select(child);
    }
    void reparent(const std::vector<int>& objects, int parent) {
        auto changed = edits_.reparent(objects, parent);
        if (!changed)
            report(fail(changed.error()), {});
        else if (*changed)
            report({}, "Reparented " + std::to_string(objects.size()) + " objects");
    }
    void eraseObject() { if (edits_.eraseObject()) select(-1); }
    void applyField(InspectorField field, auto&& value) {
        auto result = InspectorEdit::apply(document_, std::move(field), std::forward<decltype(value)>(value));
        if (!result) report(fail(result.error()), {});
        else if (*result) report({}, "Modified");
    }
    void commit() {
        if (field_.empty())
            return;
        if (field_ == std::exchange(originalField_, {}) && draft_ == originalDraft_) {
            field_.clear();
            canvasSelected_ = false;
            return;
        }
        if (field_ == "Canvas W" || field_ == "Canvas H") {
            canvasSelected_ = false;
            auto size = field_ == "Canvas W" ? document_.edit.scene().canvasWidth : document_.edit.scene().canvasHeight;
            if (draft_.empty() || draft_ == std::to_string(size)) {
                field_.clear();
                return;
            }
        }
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
        const auto editing = std::exchange(field_, {});
        if (focusedField_ && focusedField_->label() == editing)
            applyField(*focusedField_, draft_);
        focusedField_.reset();
    }

    void keyboard(auto& w) {
        auto pressed = [&](Alpha::Engine::Key key) { return w.isKeyPressed(key); };
        bool ctrl = w.isKeyDown(Alpha::Engine::Key::LeftCtrl) || w.isKeyDown(Alpha::Engine::Key::RightCtrl);
        if (!field_.empty()) {
            if (pressed(Alpha::Engine::Key::Escape)) {
                if (field_ == "Search")
                    components_.reset();
                if (field_ == "LuaField")
                    customFocus_.clear();
                field_.clear();
                return;
            }
            if (FieldInput::edit(field_, draft_, canvasSelected_, w)) return;
            if (pressed(Alpha::Engine::Key::Enter) || pressed(Alpha::Engine::Key::NumpadEnter) ||
                ui_.mouse.pressed || (ctrl && pressed(Alpha::Engine::Key::S)))
                commit();
            if (!ctrl)
                return;
        }
        if (asset_.active() && !play_.playing()) {
            if (pressed(Alpha::Engine::Key::Escape) || (ctrl && pressed(Alpha::Engine::Key::W))) asset_.close();
            else if (ctrl && pressed(Alpha::Engine::Key::P)) dispatch(Cmd::TogglePlay);
            else if (ctrl && pressed(Alpha::Engine::Key::S) && asset_.slicing()) saveSprite(false);
            else if (ctrl && asset_.slicing() && (pressed(Alpha::Engine::Key::Z) || pressed(Alpha::Engine::Key::Y)))
                asset_.sprites.undo(pressed(Alpha::Engine::Key::Y) || w.isKeyDown(Alpha::Engine::Key::LeftShift) || w.isKeyDown(Alpha::Engine::Key::RightShift));
            else if (!ctrl && pressed(Alpha::Engine::Key::F)) asset_.reset();
            else if (!ctrl && asset_.slicing()) {
                for (auto key : {Alpha::Engine::Key::Space,Alpha::Engine::Key::Left,Alpha::Engine::Key::Right,Alpha::Engine::Key::Delete})
                    if (pressed(key)) asset_.sprites.shortcut(key);
            }
            return;
        }
        if (ctrl && pressed(Alpha::Engine::Key::P)) dispatch(Cmd::TogglePlay);
        else if (play_.playing()) {
            if (ctrl && pressed(Alpha::Engine::Key::LeftBracket))
                play_.paused = !play_.paused;
            if (ctrl && pressed(Alpha::Engine::Key::RightBracket))
                play_.paused = play_.step = true;
        } else if (ctrl && pressed(Alpha::Engine::Key::Tab)) {
            creator_.active = false;
            script_.cycle(w.isKeyDown(Alpha::Engine::Key::LeftShift) || w.isKeyDown(Alpha::Engine::Key::RightShift));
        } else if (ctrl && pressed(Alpha::Engine::Key::S)) {
            if (w.isKeyDown(Alpha::Engine::Key::LeftShift) || w.isKeyDown(Alpha::Engine::Key::RightShift)) dispatch(Cmd::SaveAll);
            else report(document_.save(), "Saved assets/scenes.json");
        } else if (ctrl && pressed(Alpha::Engine::Key::D)) duplicate();
        else if (ctrl && pressed(Alpha::Engine::Key::B)) {
            const bool shift = w.isKeyDown(Alpha::Engine::Key::LeftShift) || w.isKeyDown(Alpha::Engine::Key::RightShift);
            dispatch(EditorKeys::workspace(Alpha::Engine::Key::B, shift));
        }
        else if (pressed(Alpha::Engine::Key::F2) && document_.edit.object()) {
            focusField(InspectorField::name(), document_.edit.object()->name);
        } else if (pressed(Alpha::Engine::Key::Escape)) {
            creator_.active=false;
            select(-1);
        } else if (!ctrl && (pressed(Alpha::Engine::Key::Up) || pressed(Alpha::Engine::Key::Down) ||
                             pressed(Alpha::Engine::Key::Left) || pressed(Alpha::Engine::Key::Right))) {
            auto key = pressed(Alpha::Engine::Key::Up) ? Alpha::Engine::Key::Up :
                       pressed(Alpha::Engine::Key::Down) ? Alpha::Engine::Key::Down :
                       pressed(Alpha::Engine::Key::Left) ? Alpha::Engine::Key::Left : Alpha::Engine::Key::Right;
            select(tree_.navigate(document_.edit, key));
        }
        else if (ctrl && (pressed(Alpha::Engine::Key::Z) || pressed(Alpha::Engine::Key::Y)))
            document_.undo(pressed(Alpha::Engine::Key::Y) || w.isKeyDown(Alpha::Engine::Key::LeftShift) ||
                           w.isKeyDown(Alpha::Engine::Key::RightShift));
        else if (!ctrl && (pressed(Alpha::Engine::Key::W) || pressed(Alpha::Engine::Key::E) ||
                           pressed(Alpha::Engine::Key::R)))
            transform_.setMode(pressed(Alpha::Engine::Key::W) ? TransformTool::Mode::Move
                                  : pressed(Alpha::Engine::Key::E) ? TransformTool::Mode::Rotate
                                                                   : TransformTool::Mode::Scale);
        else if (!ctrl && document_.edit.scene().spatial() &&
                 (pressed(Alpha::Engine::Key::X) || pressed(Alpha::Engine::Key::Y) || pressed(Alpha::Engine::Key::Z)))
            transform_.axis(pressed(Alpha::Engine::Key::X) ? 1 : pressed(Alpha::Engine::Key::Y) ? 2 : 3);
        else if (!ctrl && pressed(Alpha::Engine::Key::T))
            transform_.toggleGizmo();
        else if (!ctrl && navigation_.mode != Navigation::Look && pressed(Alpha::Engine::Key::S))
            snap_ = !snap_;
        else if (!ctrl && navigation_.mode != Navigation::Look &&
                 (pressed(Alpha::Engine::Key::LeftBracket) || pressed(Alpha::Engine::Key::RightBracket)))
            transform_.adjustSnap(document_.edit.scene().spatial(),
                                  pressed(Alpha::Engine::Key::RightBracket) ? 1 : -1);
        else if (!ctrl && pressed(Alpha::Engine::Key::F))
            navigation_.focus = true;
        else if (!ctrl && pressed(Alpha::Engine::Key::Home))
            navigation_.reset = true;
        else if (pressed(Alpha::Engine::Key::Delete))
            eraseObject();
    }

    void beginCreate() {
        asset_.close();
        script_.hide();
        if (script_.active) return;
        creator_.choose(Creator::Component);
        field_.clear();
    }
    void openSource(std::filesystem::path path, unsigned line = 0) {
        asset_.close();
        closeStages();
        creator_.active = false;
        field_.clear();
        script_.openSource(path, line);
        if (!script_.active || script_.document().path != path)
            report(fail(script_.info), {});
    }
    void openStyle() {
        std::error_code ec;
        if (!std::filesystem::exists(EditorStyleSource::path(), ec) && !ec) {
            auto layout = readDocumentFile(EditorStyleSource::initial());
            if (!layout) {
                report(fail(layout.error()), {});
                return;
            }
            if (auto status = Creator::create(EditorStyleSource::path(), *layout); !status) {
                report(std::move(status), {});
                return;
            }
        }
        style_.example = false;
        openSource(EditorStyleSource::path());
        refreshAt_ = {};
    }
    void attach(const Alpha::Engine::Levels::Component& component) {
        auto* object = document_.edit.object();
        if (!object || std::ranges::find(object->components, component.type,
                                         &Alpha::Engine::Levels::Component::type) != object->components.end())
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
        unsigned slot = 0;
        if (kind == Creator::Screen)
            for (auto& object : document_.edit.scene().objects)
                for (auto& c : object.components)
                    slot += c.type.starts_with("UI/");
        if (auto result = creator_.save(slot); !result) {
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
        if (build_.standalone()) {
            report(std::move(status), "Game build finished");
            return;
        }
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
    void build(bool game) {
        if (play_.playing())
            return;
        if (save())
            report(build_.start(game), "Building " + (game ? Editor::project.name : Editor::project.target));
    }
    void newScene(bool spatial) {
        edits_.newScene(spatial);
        resetView();
        select(spatial ? 0 : -1);
    }
    void deleteScene() {
        if (!edits_.deleteScene()) return;
        resetView();
        select(-1);
    }
    void duplicate() {
        auto index = edits_.duplicate();
        if (!index) report(fail(index.error()), {});
        else if (*index >= 0)
            selectionChanged(document_.edit.selection(), *index);
    }
    bool save() {
        if (origin_) {
            syncOrigin();
            if (origin_->blocked() || origin_->dragging()) return false;
        }
        if (!script_.saveAll()) {
            report(fail(script_.info), {});
            return false;
        }
        const bool saveScene = document_.dirty;
        auto status = saveScene ? document_.save() : Status{};
        const bool saved = bool(status);
        report(std::move(status), saveScene ? "Saved assets/scenes.json" : "Saved assets");
        return saved;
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
    using Cmd = EditorCommand;
    bool dispatch(Cmd command) {
        switch (command) {
        case Cmd::FindFile: case Cmd::FindText: case Cmd::ReplaceText:
            findProject(command != Cmd::FindFile, command == Cmd::ReplaceText);
            break;
        case Cmd::Close: script_.hide(); break;
        case Cmd::Cycle: case Cmd::CycleBack: script_.cycle(command == Cmd::CycleBack); break;
        case Cmd::SaveAll: save(); break;
        case Cmd::Build: case Cmd::BuildGame:
            if (!build_.running()) build(command == Cmd::BuildGame);
            break;
        case Cmd::TogglePlay: togglePlay(); break;
        case Cmd::Undo: case Cmd::Redo:
            if (widgets_) {
                script_.undo(command == Cmd::Redo);
                if (auto status = widgets_->change(script_.document().text, false); !status) {
                    script_.undo(command != Cmd::Redo);
                    report(std::move(status), {});
                }
            } else if (origin_) {
                origin_->undo(command == Cmd::Redo);
                syncOrigin();
            } else if (script_.active)
                script_.undo(command == Cmd::Redo);
            else document_.undo(command == Cmd::Redo);
            break;
        default: return false;
        }
        return true;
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
            dispatch(Cmd::TogglePlay);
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
            dispatch(Cmd::SaveAll);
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
        } else if (key == "CloseFile") dispatch(Cmd::Close);
        else if (key == "Expand")
            script_.wide = !script_.wide;
        else if (key == "Preview")
            previewEnabled_ = !previewEnabled_;
        else if (key == "AddComponent" && document_.edit.object()) {
            script_.hide();
            creator_.active = false;
            componentView_ = true;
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
        else if (key == "Build") dispatch(Cmd::Build);
        else if (key == "BuildGame") dispatch(Cmd::BuildGame);
        else if (key == "Undo") dispatch(Cmd::Undo);
        else if (key == "Redo") dispatch(Cmd::Redo);
        else if (key == "FindFile") dispatch(Cmd::FindFile);
        else if (key == "FindText") dispatch(Cmd::FindText);
        else
            report(fail("Unavailable editor action - " + std::string(key)), {});
    }
    void toolbar() {
        const int mid = std::max(670, ui_.width / 2);
        const Box playButton{mid - 90, 6, 60, 26};
        if (ui_.click(playButton)) dispatch(Cmd::TogglePlay);
        const bool edit = !play_.playing();
        ui_.fill({0, 0, ui_.width, 38}, 0x303030);
        ui_.text({12, 0, 128, 38}, "AlphaEngine", 0xf2f2f2);
        const auto save = script_.pending() ? "Save All" : document_.dirty ? "Save *" : "Save";
        if (ui_.button({124, 7, 58, 24}, save, false, edit)) dispatch(Cmd::SaveAll);
        if (ui_.button({186, 7, 50, 24}, "Undo", false, edit)) dispatch(Cmd::Undo);
        if (ui_.button({237, 7, 50, 24}, "Redo", false, edit)) dispatch(Cmd::Redo);
        const bool canBuild = edit && !build_.running();
        if (ui_.button({295, 7, 105, 24}, "Build Module", false, canBuild)) dispatch(Cmd::Build);
        if (ui_.button({405, 7, 90, 24}, "Build Game", false, canBuild)) dispatch(Cmd::BuildGame);
        if (ui_.button({500, 7, 83, 24}, "Editor UI",
                       script_.active && style_.editing(script_.document().path), edit))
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
                     edit ? Editor::project.name.c_str()
                          : std::string(play_.name()) + "   /   Frame " + std::to_string(play_.frames),
                     dim);
    }

    void hierarchy(int width, int bottom) {
        if (widgets_) return widgets_->hierarchy(ui_,width,bottom);
        if (origin_) return origin_->hierarchy(ui_,width,bottom);
        tree_.draw(
            ui_, width, bottom, document_, !play_.playing(),
            [&](int i, bool control, bool shift, const std::vector<int>& order) {
                select(i, control, shift, order);
                if (i >= 0 && !control && !shift && ui_.gestures.twice && !play_.playing())
                    navigation_.focus = true;
            },
            [&](bool child) { addObject(child); }, [&](const std::vector<int>& items, int parent) { reparent(items, parent); });
    }
    SpriteLibrary spriteLibrary_;
    const SpriteClip* spriteFor(const Object& object) {
        if (!object.material.starts_with("materials/sprites/") || previewFailed_ || build_.running()) return nullptr;
        static const std::filesystem::path root = Editor::project.root / "assets";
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
        auto key = asset_.sprites.save(Editor::project.root / "assets",
                                       Editor::project.build / "bin/assets",
                                       [&](const auto& path) { return script_.modified(path); },
                                       [&](const auto& path) { return runtime_.invalidateResource(path); },separate);
        if (!key) { report(fail(key.error()), {}); return; }
        files_.refresh();
        components_.materials.close();
        spriteLibrary_.clear();
        if (add) {
            auto clip = asset_.sprites.clip();
            auto b = clip.frames[0];
            double factor = std::min({1., double(scene.canvasWidth)/b.w, double(scene.canvasHeight)/b.h});
            int w = std::max(1,int(b.w*factor)), h = std::max(1,int(b.h*factor));
            Object object{asset_.sprites.name.substr(0,31), "Rectangle", scene.canvasWidth/2+int(w*(clip.settings.pivotX*.001f-.5f)),
                          scene.canvasHeight/2+int(h*(clip.settings.pivotY*.001f-.5f)), w, h, "#ffffff"};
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
        const auto assets = Editor::project.root/"assets";
        if (ModelImport::image(path)) {
            auto key = AssetImport::importImage(runtime_,path,assets,Editor::project.build/"bin/assets");
            if (!key) { report(fail(key.error()),{}); return; }
            if (assets/ *key != path) files_.refresh();
            report(asset_.open(runtime_,assets/ *key,assets),"Preview " + *key);
        } else if (auto result = asset_.open(runtime_,path,assets); !result)
            report(fail(result.error()), {});
    }
    void findProject(bool content, bool replace = false) {
        if (play_.playing() || finder_.writing() || !script_.finishField()) return;
        if (!field_.empty()) commit();
        if (!field_.empty()) return;
        const auto& doc = script_.document();
        auto selection = !finder_.active() && script_.active &&
                         std::max(doc.cursor,doc.anchor) - std::min(doc.cursor,doc.anchor) <= 256
            ? doc.selection() : std::string{};
        finder_.open(content, content ? script_.drafts() : ProjectSearch::Drafts{}, std::move(selection), replace);
        sceneMouse_.cancel();
    }
    static bool replacesScenes(std::span<const ProjectChange> changes) {
        const auto assets = Editor::project.root / "assets";
        return std::ranges::any_of(changes, [&](const auto& change) {
            if (change.draft) return false;
            if (change.path == assets / "scenes.json") return true;
            auto relative = change.path.lexically_relative(assets);
            return !relative.empty() && (*relative.begin() == "scenes" || *relative.begin() == "origins");
        });
    }
    Status prepareProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        if (document_.dirty && replacesScenes(changes)) return fail("Save scene edits before replacing text in scene files");
        return script_.validateProjectChanges(changes, direction);
    }
    void finishProjectChanges(std::span<const ProjectChange> changes, ProjectChangeDirection direction) {
        script_.acceptProjectChanges(changes, direction);
        files_.refresh();
        if (replacesScenes(changes)) {
            if (auto status = document_.load(); !status) report(std::move(status), {});
            else {
                restoreHistory();
                select(-1);
            }
        }
    }
    void browse(const std::filesystem::path& path, bool fromSearch = false, std::string_view query = {},
                std::size_t offset = 0, SearchOptions options = {}) {
        auto request = AssetOpening::resolve(Editor::project.root,path,fromSearch,!query.empty(),
                                                !build_.running() && !play_.playing());
        using Kind=AssetOpening::Kind;
        if (request.kind==Kind::Invalid) { files_.refresh(); return; }
        closeStages();
        if (request.kind==Kind::Preview) { pendingPreview_=path; return; }
        asset_.close();
        switch(request.kind) {
        case Kind::Origin:
            inspectOrigin(path.filename().generic_string());
            break;
        case Kind::Text:
            creator_.active = false;
            field_.clear();
            script_.browse(path);
            if (!query.empty() && script_.active && script_.document().path == path) script_.revealMatch(offset, query, options);
            break;
        case Kind::Info: report({},std::move(request.message)); break;
        case Kind::TooLarge: report(fail("File is too large to open"),{}); break;
        default: break;
        }
    }
    void dropAsset(const std::filesystem::path& file, bool place, float x, float y) {
        if (ModelImport::image(file)) {
            previewAsset(file);
            return;
        }
        auto& edit=document_.edit;
        const auto assets=Editor::project.root/"assets";
        const auto relative=file.lexically_relative(assets).generic_string();
        if (place && !relative.empty() && materialPath(relative) && edit.object() && edit.object()->role!="Camera") {
            document_.store("Assign material");
            edit.object()->material=relative;
            select(edit.index);
            report({},"Assigned "+relative);
            return;
        }
        auto path=AssetImport::import(runtime_,file,assets,Editor::project.build/"bin/assets");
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
        auto point=TransformTool::point(sceneView_.camera().eye(camera),camera,view_,x,y);
        select(AssetDrop::add(document_,*path,point));
        focusRequested_=true;
        report({}, "Added " + path->key + " (" + std::to_string(path->parts.size()) + " parts) " + path->warning);
    }
    void project(int width, int bottom, Window* window) {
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
            int half = (width - 10) / 2;
            if (ui_.button({4, bottom + 31, half, 22}, "Find File")) dispatch(Cmd::FindFile);
            if (ui_.button({6 + half, bottom + 31, half, 22}, "Find Text")) dispatch(Cmd::FindText);
            auto within = [](const auto& path, const auto& file) {
                auto relative = file.lexically_relative(path);
                return !relative.empty() && *relative.begin() != "..";
            };
            auto modifiedFile = [&](const auto& path) {
                return (asset_.slicing() && within(path, asset_.path)) || script_.modified(path);
            };
            auto closePreview = [&](const auto& path) {
                if (widgets_ && within(path, widgets_->source().path)) widgets_.reset();
                if (asset_.active() && within(path, asset_.path)) asset_.close();
                if (within(path, pendingPreview_)) pendingPreview_.clear();
            };
            files_.draw(ui_, width, bottom + 56, window, modifiedFile,
                        [&](const auto& path) { return document_.usesFile(path); },
                        [&](const auto& path) { browse(path); },
                        [&](Status status) { report(std::move(status), "File operation complete"); },
                        [&](const auto& from, const auto& to) { closePreview(from); return script_.fileMoved(from, to); },
                        [&](const auto& path) { closePreview(path); return script_.fileRemoved(path); },
                        [&](const auto& paths, auto format) {
                            report(conversion_.start(output_, paths, format), "Converting UI");
                        });
            return;
        }
        files_.cancel();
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

    Box fieldBox(int y, std::string_view title) {
        int offset = title.contains('.') ? std::clamp(int(title.size()) * 8 + 20, 85,
                                                      std::max(85, ui_.width - panels_.right - 88))
                                         : 85;
        ui_.text({panels_.right + 12, y, offset - 15, 24}, title, dim);
        return {panels_.right + offset, y, ui_.width - panels_.right - offset - 13, 24};
    }
    void field(int y, std::string title, std::string value, std::string key = {}) {
        editBox(fieldBox(y, title), value, key.empty() ? title : key);
    }
    void textField(int y, InspectorField field, const std::string& value) {
        const auto input = fieldBox(y, field.label());
        drawField(input, value, field.label());
        if (!play_.playing() && ui_.click(input)) focusField(field, value);
    }
    void focusField(const InspectorField& field, const std::string& value) {
        focusField(field.label(), value);
        focusedField_ = field;
    }
    void focusField(const std::string& key, const std::string& value) {
        focusedField_.reset();
        field_ = key;
        canvasSelected_ = key == "Canvas W" || key == "Canvas H";
        draft_ = value;
        originalField_ = key;
        originalDraft_ = value;
    }
    void drawField(Box input, const std::string& value, const std::string& key, bool hovered = false) {
        bool selected = canvasSelected_ && key == field_ && (key == "Canvas W" || key == "Canvas H");
        ui_.fill(input, selected ? 0x325d89 : hovered ? 0x303030 : 0x242424);
        ui_.outline(input, key == field_ || numberDrag_.editing(key) ? blue : border);
        ui_.text({input.x + 6, input.y, input.w - 10, 24}, key == field_ ? draft_ + "|" : value);
    }
    void editBox(Box input, const std::string& value, const std::string& key) {
        drawField(input, value, key);
        if (!play_.playing() && ui_.click(input)) focusField(key, value);
    }
    void numberBox(Box input, double value, InspectorField field, InspectorNumber number) {
        const auto& key = field.label();
        const bool hover = !play_.playing() && !components_.choicesOpen() && !numberDrag_.active() && ui_.hover(input);
        const auto label = InspectorNumber::text(value);
        numberHover_ |= hover && field_ != key;
        drawField(input, label, key, hover);
        if (!hover || !ui_.click(input)) return;
        if (!ui_.mouse.down) {
            focusField(field, label);
        } else {
            const auto box = ui_.absolute(input);
            auto mouse = ui_.mouse;
            mouse.x += box.x - input.x;
            mouse.y += box.y - input.y;
            mouse.pressX += box.x - input.x;
            mouse.pressY += box.y - input.y;
            field_.clear();
            numberDrag_.begin(document_, mouse, box, std::move(field), label, value, number);
        }
    }
    void numericField(int y, InspectorField field, double value, InspectorNumber number) {
        const auto box = fieldBox(y, field.label());
        numberBox(box, value, std::move(field), number);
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
        if (ui_.button({x, y, w, 22}, "View Origin / " + object.origin, false, edit))
            inspectOrigin(object.origin);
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
    std::optional<InspectorField::Value> commonValue(const InspectorField& field) {
        auto& selection = document_.edit;
        const int active = selection.index;
        std::optional<InspectorField::Value> common;
        for (int index : selection.selection()) {
            selection.index = index;
            auto value = field.read(selection);
            if (!value) {
                selection.index = active;
                report(fail(value.error()), {});
                return {};
            }
            if (common && *common != *value) {
                selection.index = active;
                return {};
            }
            common = std::move(*value);
        }
        selection.index = active;
        return common;
    }
    void groupTextField(int y, InspectorField field) {
        auto value = commonValue(field);
        const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
        const auto input = fieldBox(y, field.label());
        drawField(input, text ? *text : "<mixed>", field.label());
        if (!play_.playing() && ui_.click(input))
            focusField(field, text ? *text : "");
    }
    void groupNumberField(int y, InspectorField field, InspectorNumber number, bool sceneUnits = false) {
        auto value = commonValue(field);
        const auto input = fieldBox(y, field.label());
        if (value) {
            auto numeric = std::visit([](const auto& item) -> std::optional<double> {
                using T = std::decay_t<decltype(item)>;
                if constexpr (std::is_arithmetic_v<T>)
                    return double(item);
                else
                    return {};
            }, *value);
            if (numeric) {
                if (sceneUnits)
                    *numeric = document_.edit.scene().display(int(std::lround(*numeric)));
                numberBox(input, *numeric, std::move(field), number);
                return;
            }
        }
        drawField(input, "<mixed>", field.label());
        if (!play_.playing() && ui_.click(input))
            focusField(field, "");
    }
    void groupInspector(int x, int w, bool edit) {
        auto& selection = document_.edit;
        auto& scene = selection.scene();
        const auto indices = selection.selection();
        ui_.text({x, 158, w, 24}, std::to_string(indices.size()) + " objects selected", 0x9fcdfa);
        groupTextField(188, InspectorField::name());
        bool allCameras = std::ranges::all_of(indices, [&](int i) { return scene.objects[i].role == "Camera"; });
        bool anyCamera = std::ranges::any_of(indices, [&](int i) { return scene.objects[i].role == "Camera"; });
        int y = 218;
        if (scene.spatial()) {
            const auto unit = [&](int value) { return scene.display(value); };
            const InspectorNumber position{unit(1), unit(-100000), unit(100000)};
            const InspectorNumber size{unit(1), unit(1), unit(100000)};
            groupNumberField(y, InspectorField::positionX(), position, true);
            y += 30;
            groupNumberField(y, InspectorField::positionY(), position, true);
            y += 30;
            groupNumberField(y, InspectorField::positionZ(), position, true);
            y += 30;
            groupNumberField(y, InspectorField::rotationX(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupNumberField(y, InspectorField::rotationY(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupNumberField(y, InspectorField::rotationZ(), InspectorNumber::integer(-360, 360));
            y += 30;
            if (allCameras) {
                groupNumberField(y, InspectorField::fov(), InspectorNumber::integer(1, 179));
                y += 30;
            } else if (!anyCamera) {
                groupNumberField(y, InspectorField::width(), size, true);
                y += 30;
                groupNumberField(y, InspectorField::height(), size, true);
                y += 30;
                groupNumberField(y, InspectorField::depth(), size, true);
                y += 30;
                groupNumberField(y, InspectorField::scaleX(), {.01, .0001, 10000});
                y += 30;
                groupNumberField(y, InspectorField::scaleY(), {.01, .0001, 10000});
                y += 30;
                groupNumberField(y, InspectorField::scaleZ(), {.01, .0001, 10000});
                y += 30;
                groupTextField(y, InspectorField::color());
                y += 30;
            }
        } else {
            groupNumberField(y, InspectorField::positionX(), InspectorNumber::integer(0, scene.canvasWidth));
            y += 30;
            groupNumberField(y, InspectorField::positionY(), InspectorNumber::integer(0, scene.canvasHeight));
            y += 30;
            groupNumberField(y, InspectorField::width(), InspectorNumber::integer(1, scene.canvasWidth));
            y += 30;
            groupNumberField(y, InspectorField::height(), InspectorNumber::integer(1, scene.canvasHeight));
            y += 30;
            groupNumberField(y, InspectorField::rotationZ(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupTextField(y, InspectorField::color());
            y += 30;
        }
        y += 12;
        const int half = w / 2;
        if (ui_.button({x, y, half - 2, 25}, "Duplicate", false, edit))
            duplicate();
        const int cameras = int(std::ranges::count(scene.objects, std::string_view("Camera"), &Object::role));
        const int selectedCameras = int(std::ranges::count_if(indices, [&](int i) {
            return scene.objects[i].role == "Camera";
        }));
        const bool canDelete = edit && (!selectedCameras || cameras > selectedCameras);
        if (ui_.button({x + half, y, w - half, 25}, "Delete", false, canDelete)) {
            eraseObject();
            return;
        }
        if (!edit)
            ui_.text({x, y + 34, w, 24}, "Group editing is unavailable in Play mode", dim);
    }
    void inspector(Alpha::Engine::Window* window) {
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
            closeStages();
            script_.draw(ui_, panels_.right, window);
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
                [&](const auto& key) { openSource(Editor::project.root/"assets"/key); },
                [&](bool alpha) { sliceSprite(alpha); });
            return;
        }
        if (widgets_ && edit) {
            if (widgets_->inspector(ui_, x, w)) {
                openSource(widgets_->source().path);
                return;
            }
            if (auto* owner = e.object(); owner && !origin_ && !build_.running() && ui_.height > 480) {
                const auto type = widgets_->componentType();
                if (!type.empty() &&
                    (!document_.catalog || document_.catalog->allow({type, {}}, owner->components)) &&
                    std::ranges::none_of(owner->components, [&](const auto& c) { return c.type == type; }) &&
                    ui_.button({x, ui_.height - 62, w, 25}, "Attach to " + owner->name)) {
                    attach({type, {}});
                    closeStages();
                    componentView_ = true;
                    components_.reveal(*owner, type);
                    report({}, "Attached " + type + " to " + owner->name);
                }
            }
            return;
        }
        if (origin_ && edit) {
            ui_.text({x, 44, w, 24}, "Origin / edits apply to all", 0x93c5f5);
            ui_.text({x, 72, w, 24}, origin_->name);
            if (origin_->blocked())
                origin_->resolve(ui_, document_, x, w);
            else if (ui_.button({x, 103, w, 25}, "Add to scene", true))
                originResult(Origin::insert(document_, origin_->name), "Added Origin");
            else if (ui_.button({x, 134, w, 24}, "Back to scene"))
                closeStages();
            else
                origin_->inspector(ui_, x, w, [&](auto source) { inspectUI(std::move(source)); }, &components_);
            return;
        }
        ui_.text({x, 40, w, 26}, "Inspector");
        const auto* widget = edit && componentView_ && previewEnabled_ ? preview_.selected() : nullptr;
        if (widget) {
            const auto& source = preview_.source(*widget);
            ui_.text({x, 70, w, 23}, widget->components, 0x93c5f5);
            ui_.text({x, 94, w, 22}, widget->text.empty() ? source.path.filename().string() : widget->text);
            if (ui_.button({x, 120, w / 2 - 2, 24}, "Isolate")) inspectUI(source, preview_.ordinal());
            if (ui_.button({x + w / 2, 120, w - w / 2, 24}, "View UI")) inspectUI(source);
            if (!source.owner) {
                if (ui_.button({x, 154, w, 24}, "Open " + source.path.filename().string()))
                    openSource(source.path);
                return;
            }
        } else {
            textField(78, InspectorField::sceneName(), e.scene().name);
            if (ui_.button({x, 110, w, 23}, "Delete Scene", false, edit && e.data.scenes.size() > 1))
                deleteScene();
        }
        auto* o = e.object();
        if (!o) {
            if (e.scene().spatial()) ui_.text({x, 160, w, 24}, "No selection", dim);
            else {
                numericField(160, InspectorField::canvasWidth(), e.scene().canvasWidth, InspectorNumber::integer(1));
                numericField(190, InspectorField::canvasHeight(), e.scene().canvasHeight, InspectorNumber::integer(1));
            }
            return;
        }
        if (e.selection().size() > 1) {
            groupInspector(x, w, edit);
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
            openSource(Editor::project.root / std::exchange(materials.requested, {}));
            return;
        }
        if (ui_.button({x + w - 134, 41, 134, 24}, componentView_ ? "Object" : "Components", componentView_)) {
            componentView_ = !componentView_;
            components_.reset();
        }
        if (componentView_) {
            componentList(x, w, 154, object);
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
        textField(188, InspectorField::name(), o->name);
        ui_.text({x, 218, 53, 23}, "Type", dim);
        if (o->role == "Cube" || o->role == "Pyramid") {
            if (ui_.button({x + 54, 218, w - 54, 23}, o->role, false, edit)) {
                document_.store("Change shape");
                o->role = o->role == "Cube" ? "Pyramid" : "Cube";
            }
        } else {
            ui_.text({x + 60, 218, w - 60, 23}, o->role, 0xe0e0e0);
        }
        parentRow(248);
        if (ui_.button({x, 278, w / 2 - 2, 25}, "Duplicate", false, edit)) {
            duplicate();
            return;
        }
        if (ui_.button({x + w / 2, 278, w / 2, 25}, "Delete", false, edit && e.scene().canErase(e.index))) {
            eraseObject();
            return;
        }
        if (e.object() && edit) {
            originControls(x, 310, w, *e.object(), edit);
            o = e.object();
            if (!o) return;
        }
        auto section = [&](int y, const char* title) {
            ui_.fill({x, y, w, 24}, 0x303030);
            ui_.text({x + 6, y, w - 12, 24}, title, 0xeeeeee);
        };
        const int appearanceTop = o->spatial() ? 600 : 592;
        const int componentTop = appearanceTop + (o->role == "Camera" ? 0 : o->role == "Model" ? 134 : 104);
        const bool inlineComponents = ui_.height >= componentTop + 195;
        if (inlineComponents)
            section(370, "Components");
        else if (ui_.button({x, 370, w, 24}, "+ Add Component", false, edit)) {
            componentView_ = true;
            components_.open();
            field_ = "Search";
            draft_.clear();
            return;
        }
        section(400, "Transform");
        if (o->spatial()) {
            auto& scene = e.scene();
            ui_.text({x, 430, 69, 24}, "1 unit =", dim);
            numberBox({x + 73, 430, w - 141, 24}, scene.unitScale, InspectorField::unitSize(), {.01, .0001, 10000});
            if (ui_.button({x + w - 65, 430, 65, 24}, scene.unitAlias.empty() ? "Units" : scene.unitAlias,
                           false, edit)) {
                document_.store("Change unit label");
                scene.unitAlias = scene.unitAlias.empty() ? "m" : scene.unitAlias == "m" ? "ft" : "";
            }
            const int step = (w - 72) / 3;
            for (int i = 0; i < 3; ++i)
                ui_.text({x + 73 + i * step, 457, step - 3, 18}, i == 0 ? "X" : i == 1 ? "Y" : "Z",
                         i == 0 ? 0xe58d88 : i == 1 ? 0x97ca96 : 0x81b4e1, true);
            auto row = [&](int y, const std::string& title, InspectorField kx, InspectorField ky, InspectorField kz,
                           double vx, double vy, double vz, InspectorNumber number) {
                ui_.text({x, y, 71, 24}, title, dim);
                numberBox({x + 73, y, step - 3, 24}, vx, std::move(kx), number);
                numberBox({x + 73 + step, y, step - 3, 24}, vy, std::move(ky), number);
                numberBox({x + 73 + step * 2, y, step - 3, 24}, vz, std::move(kz), number);
            };
            const auto suffix = scene.unitAlias.empty() ? "" : " " + scene.unitAlias;
            row(477, "Pos" + suffix, InspectorField::positionX(), InspectorField::positionY(), InspectorField::positionZ(),
                scene.display(o->x), scene.display(o->y), scene.display(o->z),
                {scene.display(1), scene.display(-100000), scene.display(100000)});
            row(507, "Rotation", InspectorField::rotationX(), InspectorField::rotationY(), InspectorField::rotationZ(),
                o->rx, o->ry, o->rz, InspectorNumber::integer(-360, 360));
            if (o->role == "Camera") {
                auto* lens = object ? object->getComponent<Camera3D>() : nullptr;
                numericField(537, InspectorField::fov(), lens ? lens->verticalFov : o->width, InspectorNumber::integer(1, 179));
                numericField(567, InspectorField::priority(), lens ? lens->priority : o->cameraPriority(), InspectorNumber::integer());
            } else {
                row(537, "Size" + suffix, InspectorField::width(), InspectorField::height(), InspectorField::depth(),
                    scene.display(o->width), scene.display(o->height), scene.display(o->depth),
                    {scene.display(1), scene.display(1), scene.display(10000)});
                row(567, "Scale", InspectorField::scaleX(), InspectorField::scaleY(), InspectorField::scaleZ(),
                    o->scaleX, o->scaleY, o->scaleZ, {.01, .0001, 10000});
            }
        } else {
            numericField(430, InspectorField::positionX(), o->x, InspectorNumber::integer(0, e.scene().canvasWidth));
            numericField(460, InspectorField::positionY(), o->y, InspectorNumber::integer(0, e.scene().canvasHeight));
            numericField(490, InspectorField::width(), o->width, InspectorNumber::integer(1, e.scene().canvasWidth));
            numericField(520, InspectorField::height(), o->height, InspectorNumber::integer(1, e.scene().canvasHeight));
            numericField(550, InspectorField::rotationZ(), o->rz, InspectorNumber::integer(-360, 360));
        }
        if (o->role != "Camera") {
            section(appearanceTop, "Appearance");
            textField(appearanceTop + 30, InspectorField::color(), o->color);
            ui_.rawFill({x, appearanceTop + 58, w, 7}, o->rgb());
            int row = appearanceTop + 72;
            if (o->role == "Model") {
                const auto model = object && object->getComponent<MeshRenderer>()
                                       ? object->getComponent<MeshRenderer>()->model.path
                                       : o->model;
                ui_.text({x, row, w, 24}, "Model: " + std::string(model), 0xadc9e4);
                row += 30;
            }
            const auto material = object && object->getComponent<Material>()
                                      ? object->getComponent<Material>()->source
                                      : o->material;
            materials.field(ui_, x, row, w, material, edit);
        }
        if (inlineComponents)
            componentList(x, w, componentTop, object);
    }

    void componentList(int x, int w, int componentTop, GameObject* object) {
        components_.draw(ui_, document_, x, w, componentTop, object, field_, draft_,
                         [&](int y, const auto& label, const auto& value, const auto& key) {
                             field(y, label, value, key);
                         }, [&](int y, const auto& label, double value, const auto& type, const ComponentNumber* info) {
                             InspectorNumber number;
                             if (info) number = {info->integral ? .25 : .01, info->minimum, info->maximum, info->integral};
                             numberBox(fieldBox(y, label), value, InspectorField::component(type, label), number);
                         });
        if (!components_.previewRequested.empty()) {
            auto type = std::exchange(components_.previewRequested, {});
            auto& owner = *document_.edit.object();
            for (const auto& c : owner.components)
                if (c.type == type)
                    inspectUI({owner.id, type, Editor::project.root / "src/ui" / type.substr(3), c.material});
        }
        if (std::exchange(components_.createUIRequested, false)) {
            beginCreate();
            if (creator_.active) creator_.choose(Creator::Screen);
        } else if (std::exchange(components_.createRequested, false))
            beginCreate();
        else if (!components_.requested.empty())
            openSource(Editor::project.root /
                           std::exchange(components_.requested, {}),
                       components_.line);
    }

    Box nativeView() const {
        return {panels_.left + 2, 40, panels_.right - panels_.left - 4, panels_.bottom - 40};
    }
    Status viewport() { return viewport(nativeView(), true); }
    Status viewport(Box region, bool header, bool refresh = false, float dt = 1.f / 60) {
        if (!play_.playing() && inspecting()) {
            const auto& source = origin_ ? origin_->scene() : document_.edit.scene();
            Alpha::Engine::Levels::View fitted{0, 0, unsigned(std::max(1, region.w - 24)),
                                               unsigned(std::max(1, region.h - 54))};
            scale_ = fitted.fit(source.canvasWidth, source.canvasHeight);
            view_ = {region.x + (region.w - int(fitted.width)) / 2,
                     region.y + 31 + (region.h - 31 - int(fitted.height)) / 2, int(fitted.width),
                     int(fitted.height)};
            bool close = false;
            Status result;
            if (widgets_) {
                styled_ = true;
                result = widgets_->draw(
                    ui_, runtime_.draw(), region, view_, dt,
                    [&](const char*) { return !previewFailed_ && !build_.running(); }, close,
                    [&](const auto& path, const auto& code, Box view, Box bar, PreviewContext& context) {
                        return !build_.running() && !previewFailed_ &&
                               dialogue_.stage(path, code, ui_, runtime_, view, bar, context);
                    });
                if (close || !result) widgets_.reset();
            } else {
                result = origin_->draw(
                    runtime_, ui_, region, view_, navigation_, tiles_, styled_,
                    [&](const Object& obj) { return spriteFor(obj); },
                    [&](const auto& path) { return previewSurface(path); }, script_.sources(), refresh, close);
                if (close || !result) closeStages();
            }
            if (!result) report(std::move(result), {});
            return {};
        }
        int a = region.x, w = region.w, right = a + w + 2, top = region.y + (header ? 31 : 0),
            bottom = region.y + region.h;
        const auto& level = document_.edit.scene();
        const bool spatial = level.spatial();
        const int cw = level.canvasWidth, ch = level.canvasHeight;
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
            if (!play_.playing() && script_.active && WidgetStage::supports(script_.document().path)) {
                if (ui_.button({a + 4, region.y + 4, 80, 22}, "View UI")) {
                    inspectUI({0, {}, script_.document().path, {}});
                    return {};
                }
            } else if (w >= 360 || !document_.edit.scene().spatial() || play_.playing())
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
                ui_.text({a + 88, region.y, 130, 31}, std::to_string(cw) + " x " + std::to_string(ch), dim);
            if (!spatial && !play_.playing() && w >= 530 && !dialogue_.source().empty() &&
                ui_.button({a + 193, region.y + 4, 85, 22}, "Dialogue", dialogue_.editing(script_))) {
                if (dialogue_.editing(script_))
                    script_.hide();
                else
                    openSource(dialogue_.source());
            }
            if (!play_.playing() && w >= (spatial ? 696 : 710))
                transform_.controls(ui_, a + (spatial ? 185 : 285), region.y + 4, spatial, snap_,
                                    w >= (spatial ? 762 : 710));
            if (w >= 280 && spatial && !play_.playing())
                sceneView_.controls(ui_, right - 274, navigation_, region.y + 4);
            if (!play_.playing() && w >= (spatial ? 430 : 350)) {
                int focusX = right - (spatial ? 333 : 246);
                if (ui_.button({focusX, region.y + 4, 57, 22}, "Focus", false,
                               document_.edit.object() != nullptr))
                    navigation_.focus = true;
            }
            if (!play_.playing() && !spatial && w >= 258 &&
                !dialogue_.toolbar(script_, ui_,
                                  {right - 254, region.y + 4, 246, 22})) {
                                
                const int y = region.y + 4;
                                
                if (ui_.button(
                        {right - 254, y, 50, 22},
                        "Fit",
                        canvasView_.canvas.zoom == 1 &&
                        canvasView_.canvas.x == cw * .5f &&
                        canvasView_.canvas.y == ch * .5f))
                    navigation_.reset = true;
                
                if (ui_.button(
                        {right - 202, y, 60, 22},
                        "Grid",
                        grid_))
                    grid_ = !grid_;

                if (ui_.button({right - 140, y, 24, 22}, "-"))
                    transform_.adjustSnap(false, -1);

                if (ui_.button(
                        {right - 114, y, 80, 22},
                        "Snap " + transform_.snapLabel(false),
                        snap_))
                    snap_ = !snap_;
                
                if (ui_.button({right - 32, y, 24, 22}, "+"))
                    transform_.adjustSnap(false, 1);
            }
        }
        Alpha::Engine::Levels::View view{0, 0, unsigned(std::max(1, w - 24)), unsigned(std::max(1, bottom - top - 23))};
        scale_ = view.fit(cw, ch);
        const int vw = int(view.width), vh = int(view.height);
        view_ = {a + (w - vw) / 2, top + (bottom - top - vh) / 2, vw, vh};
        const int x = view_.x, y = view_.y;
        if (play_.playing() || spatial) {
            ui_.fill({a, top, w, y - top}, 0x222222);
            ui_.fill({a, y, x - a, vh}, 0x222222);
            ui_.fill({x + vw, y, right - 2 - x - vw, vh}, 0x222222);
            ui_.fill({a, y + vh, w, bottom - y - vh}, 0x222222);
        }
        view.x = x;
        view.y = y;
        if (play_.playing()) {
            play_.view(view);
            return {};
        }
        if (previewEnabled_ && !dialogue_.editing(script_)) {
            if (refresh || (!testing_ && preview_.stale(document_.revision(), document_.edit.page)))
                preview_.refresh(level, script_.sources(), view_, document_.revision(), document_.edit.page);
            if (!navigation_.moving() && ui_.click(view_) && !transform_.dragging() && !canvasView_.dragging() &&
                preview_.pick(view_, int(ui_.mouse.x), int(ui_.mouse.y), [&](const auto& source) {
                    select(source.owner ? document_.edit.scene().indexOf(source.owner) : -1);
                    componentView_ = true;
                    if (auto* owner = document_.edit.object()) components_.reveal(*owner, source.type);
                })) {
                ui_.mouse.pressed = false;
                if (ui_.gestures.twice) inspectUI(preview_.source(*preview_.selected()), preview_.ordinal());
            }
        }
        if (spatial) {
            auto& edit=document_.edit;
            auto& camera=edit.scene().objects[edit.scene().camera()];
            transform_.update(document_,ui_.mouse,snap_,view_,sceneView_.camera().eye(camera));
            auto status = sceneView_.draw(
                runtime_, ui_, view, document_, transform_, navigation_, tiles_,
                [&](int index, bool toggle) { select(index, toggle); },
                [&](std::vector<int> indices, int active, int anchor) {
                    selectGroup(std::move(indices), active, anchor);
                },
                [&](const auto& path) { return previewSurface(path); });
            if (ui_.click(view_) && !navigation_.moving()) {
                if (sceneView_.objectCanTransform() && edit.object() && !ui_.gestures.twice &&
                    !transform_.gizmoEnabled()) {
                    transform_.selectAxis(0);
                    transform_.begin(document_,ui_.mouse.x,ui_.mouse.y);
                }
            }
            if (!status && !testing_) {
                if (message_!=status.error()) report(std::move(status),{});
                return {};
            }
            return status;
        }
        auto status = canvasView_.draw(runtime_.draw(), navigation_,
            {view_, {a, top, w, bottom - top}, scale_, snap_, grid_, dialogue_.editing(script_)}, styled_,
            [&](int index, bool toggle) { select(index, toggle); },
            [&](std::vector<int> indices, int active, int anchor) {
                selectGroup(std::move(indices), active, anchor);
            },
            [&](const Object& o) { return spriteFor(o); },
            [&](const auto& path) { return previewSurface(path); });
        if (dialogue_.editing(script_)) {
            dialogue_.draw(script_, ui_, runtime_, view_);
            styled_ = true;
        }
        return status;
    }

    Camera2D camera_{};
    void diagnostic(std::string_view text) {
        if (text.empty() || play_.playing())
            return;
        auto location = BuildLocation::parse(text);
        if (!location.line) return;
        const auto& files = script_.files();
        auto path = (Editor::project.root / location.path).lexically_normal();
        if (std::ranges::find(files, path) == files.end()) return;
        openSource(path, location.line);
        if (script_.active && script_.document().path == path)
            script_.buildMessage(location.line, location.column, location.message);
    }
    void selectTerminal(bool active) {
        terminalTab_ = active;
        if (active) {
            outputTab_ = false;
            terminal_.activate();
        }
    }
    void drawConsole(Box box, bool output, Window* window) {
        auto command = console_.draw(ui_, box, output, window);
        if (!command.empty())
            pendingCommand_ = std::move(command);
    }
    void showConsole(Box box, bool output, Window* window, bool ownTabs = true) {
        if (!output && box.w >= 135 && box.h >= 73 && ownTabs) {
            const auto width = terminalTab_ ? 110 : 84;
            if (ui_.button({box.x + 3, box.y + 2, width, 22}, terminalTab_ ? "Editor Console" : "Terminal"))
                selectTerminal(!terminalTab_);
            if (terminalTab_)
                ui_.text({box.x + width + 9, box.y + 2, box.w - width - 12, 22}, "Terminal");
            box.y += 27;
            box.h -= 27;
        }
        if (!output && terminalTab_) {
            terminal_.draw(ui_, box, Editor::project.root);
            return;
        }
        drawConsole(box, output, window);
    }
    void console(int x, int y, int w, Window* window) {
        const int h = ui_.height - y - 23;
        ui_.fill({x, y, w, h}, 0x303030);
        if (style_.tabs(ui_, {x, y, w, h}, !play_.playing(), [&](auto key) { action(key); }))
            return;
        const bool customTabs = style_.hasTabs();
        if (customTabs) {
            if (ui_.button({x + w - 76, y + 2, 73, 22}, outputTab_ ? "Console" : "Output", outputTab_))
                outputTab_ = !outputTab_;
        } else {
            const auto width = std::min(84, (w - 12) / 3);
            if (ui_.button({x + 3, y + 2, width, 22}, "Console", !outputTab_ && !terminalTab_)) {
                outputTab_ = false;
                selectTerminal(false);
            }
            if (ui_.button({x + width + 6, y + 2, width, 22}, "Output", outputTab_))
                outputTab_ = true;
            if (ui_.button({x + 2 * width + 9, y + 2, width, 22}, "Terminal", !outputTab_ && terminalTab_))
                selectTerminal(true);
            if (w >= 3 * width + 88 &&
                ui_.button({x + w - 75, y + 2, 70, 22}, "Reload", false, !play_.playing() && !script_.active))
                action("Reload");
        }
        showConsole({x, y + 27, w, h - 27}, outputTab_, window, customTabs);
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
                : transform_.mode() == TransformTool::Mode::Rotate && !navigation_.moving() ?
                    (document_.edit.scene().spatial() ? "Rotate gizmo   X / Y / Z   Axis   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step"
                                                      : "Rotate gizmo   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step")
                : transform_.mode() == TransformTool::Mode::Scale && !navigation_.moving() ?
                    "Scale gizmo   W / E   Move / Rotate   T   Gizmo   S   Snap   [ ]   Step"
                : navigation_.mode == Navigation::Look
                    ? "WASD   Move      Q / E   Down / Up      Shift   Fast      Release RMB   Exit"
                : document_.edit.scene().spatial()
                    ? "Wheel   Zoom      MMB   Pan      Alt + LMB / Shift + MMB   Orbit      RMB   Fly      "
                      "F   Focus      T   Gizmo      S   Snap      [ ]   Step      "
                      "Home   Reset"
                    : "Wheel   Zoom      MMB / RMB   Pan      F   Focus      T   Gizmo      S   Snap      [ ]   Step      Home   Fit";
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
            frame.camera = {canvasView_.canvas.x, canvasView_.canvas.y, 0, 0, 0, 0, canvasView_.canvas.zoom};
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
        if (!frame.documentLocked)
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
                canvasView_.canvas = {c.x, c.y, std::clamp(c.zoom, .25f, 32.f),
                           document_.edit.scene().canvasWidth, document_.edit.scene().canvasHeight};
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
                auto found = std::ranges::find(files, Editor::project.root / arg);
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
        if (!finder_.active()) finder_.collectCompleted();
        const int page = document_.edit.page;
        const bool wasPlaying = play_.playing();
        if (asset_.slicing()) asset_.sprites.advance(dt);
        if (!asset_.warning.empty()) report(fail(std::exchange(asset_.warning,{})),{});
        if (conversion_.ready()) {
            files_.refresh();
            report(conversion_.finish(), "UI converted");
        }
        if (!finder_.writing() && build_.ready()) {
            numberDrag_.cancel(document_);
            finishBuild();
        }
        const bool choosing = components_.choicesOpen() || (stageField() && stageField()->choosing());
        const bool scrubbing = numberDrag_.active();
        components_.beginChoices();
        numberHover_ = false;
        const bool fileMenu = files_.capturing();
        if (auto* f = stageField(); f && f->active() && !choosing && ui_.mouse.pressed && !f->inside(ui_.mouse)) {
            if (!f->finish()) ui_.mouse.pressed = false;
            syncOrigin();
        }
        auto* shortcuts = terminal_.focused() || choosing || scrubbing || finder_.writing() || files_.naming()
            ? nullptr : window;
        if (shortcuts && !play_.playing() && !finder_.active() && window->isKeyPressed(Alpha::Engine::Key::Escape)) {
            if (inspecting() && !history_.open && !fileMenu) {
                if (widgets_) {
                    if (!widgets_->cancel()) widgets_.reset();
                } else if (!origin_->field.cancel())
                    closeStages();
                shortcuts = nullptr;
            }
            tree_.cancel();
            components_.materials.close();
            files_.cancel();
        }
        if (shortcuts && window->isKeyPressed(Alpha::Engine::Key::F7))
            example();
        if (shortcuts && !finder_.active() && window->isKeyPressed(Alpha::Engine::Key::F8))
            history_.toggle(script_.active);
        bool closingHistory = history_.open;
        if (history_.open && window && window->isKeyPressed(Alpha::Engine::Key::Escape))
            history_.open = false;
        const auto pointer = ui_.mouse;
        const auto gestures = ui_.gestures;
        if (shortcuts && !history_.open && !play_.playing() && (window->isKeyDown(Alpha::Engine::Key::LeftCtrl) || window->isKeyDown(Alpha::Engine::Key::RightCtrl))) {
            if (window->isKeyPressed(Alpha::Engine::Key::O)) dispatch(Cmd::FindFile);
            if (window->isKeyDown(Alpha::Engine::Key::LeftShift) || window->isKeyDown(Alpha::Engine::Key::RightShift)) {
                if (window->isKeyPressed(Alpha::Engine::Key::F)) dispatch(Cmd::FindText);
                if (window->isKeyPressed(Alpha::Engine::Key::H)) dispatch(Cmd::ReplaceText);
            }
        }
        const bool finding = finder_.active();
        const bool modal = history_.open || finding;
        if (scrubbing) {
            if (!window || modal || play_.playing() || window->isKeyPressed(Alpha::Engine::Key::Escape)) {
                numberDrag_.cancel(document_);
            } else {
                const bool shift = window->isKeyDown(Alpha::Engine::Key::LeftShift) || window->isKeyDown(Alpha::Engine::Key::RightShift);
                const bool alt = window->isKeyDown(Alpha::Engine::Key::LeftAlt) || window->isKeyDown(Alpha::Engine::Key::RightAlt);
                auto result = numberDrag_.update(document_, pointer, shift ? 10. : alt ? .1 : 1.,
                                                [&](const auto& key, const auto& value) { focusField(key, value); });
                if (!result) report(fail(result.error()), {});
                else if (*result) report({}, "Modified");
            }
        }
        if (modal || choosing || scrubbing) {
            ui_.mouse = {};
            ui_.gestures = {};
        }
        if (shortcuts && window->isKeyPressed(Alpha::Engine::Key::F10)) {
            style_.toggleSafe(ui_, panels_);
            sceneMouse_.cancel();
            field_.clear();
            report({}, style_.safe() ? "Default layout   /   F10 to resume Lua" : "Lua layout enabled");
        }
        if (shortcuts && !play_.playing() && window->isKeyPressed(Alpha::Engine::Key::F9)) {
            if (!style_.safe())
                style_.toggleSafe(ui_, panels_);
            openStyle();
        }
        auto events = input_.take(window);
        const bool terminalShortcut = window && !modal && !choosing && !scrubbing && window->isKeyPressed(Alpha::Engine::Key::Grave) &&
            (window->isKeyDown(Alpha::Engine::Key::LeftCtrl) || window->isKeyDown(Alpha::Engine::Key::RightCtrl));
        terminal_.begin(modal || ui_.mouse.pressed || terminalShortcut);
        console_.begin(modal || ui_.mouse.pressed);
        bool typing = fileMenu || choosing || scrubbing || terminalShortcut || terminal_.focused() || console_.focused() || closingHistory;
        if (files_.naming() && !modal) {
            typing = true;
            files_.input(events, window, [&](Status status) { report(std::move(status), "File operation complete"); });
        } else if (terminal_.focused()) terminal_.events(events, window);
        else if (!terminalShortcut && console_.focused()) {
            auto command = console_.events(events, window);
            if (!command.empty())
                pendingCommand_ = std::move(command);
        }
        if (!finder_.writing() && !pendingCommand_.empty())
            execute(std::exchange(pendingCommand_, {}), window);
        output_.flush();
        bool customInput = field_ == "LuaField";
        if (customInput && window && !modal && !typing)
            keyboard(*window);
        auto now = std::chrono::steady_clock::now();
        bool refresh = now >= refreshAt_ && !testing_;
        EditorFrame frame(document_, components_, script_, ui_, play_, runtime_, window);
        frame.terminalToggle = terminalShortcut;
        frame.documentLocked = inspecting() || choosing || scrubbing || finder_.writing();
        if (refresh) {
            refreshAt_ = now + std::chrono::milliseconds(180);
            if (!style_.safe())
                style_.refresh(script_.sources(), frame, modules_);
        }
        bool custom = style_.enabled() && layout(frame, dt);
        const bool terminalDock = custom && frame.drawing.terminalDock;
        if (terminalShortcut && !terminalDock)
            selectTerminal(outputTab_ || !terminalTab_);
        if (!custom)
            panels_.update(ui_, script_.active, script_.wide, window != nullptr);
        auto scene = custom ? frame.pane("Scene") : nativeView();
        bool header = !custom || frame.drawing.sceneHeader ||
                      (script_.active && WidgetStage::supports(script_.document().path));
        int head = header ? 31 : 0;
        bool visible = scene.w >= 40 && scene.h >= head + 30;
        if (modal || play_.playing() || widgets_ || asset_.active() || DialogueGraph::editing(script_) || !visible || (custom ? frame.flags.dragging : panels_.resizing()) ||
            canvasView_.dragging() || transform_.dragging()) {
            sceneMouse_.cancel();
            navigation_ = {};
        } else {
            Box area{scene.x + 2, scene.y + head, scene.w - 4, scene.h - head - 4};
            navigation_ = sceneMouse_.read(ui_, area, origin_ ? origin_->scene().spatial() : document_.edit.scene().spatial(), window, dt);
        }
        const bool graphActive = visible && !play_.playing() && DialogueGraph::editing(script_);
        if (!graphActive || ui_.mouse.pressed || typing || modal || customInput) graph_.blur();
        if (!typing && !modal && !navigation_.moving() && !customInput && field_ != "LuaField") {
            if (script_.active) {
                for (const auto& event : events) {
                    const auto& key=event.key;
                    if ((key.mod & Alpha::Engine::KeyModifier::Control) && !key.repeat) {
                        if (dispatch(EditorKeys::workspace(key.scancode,
                                                           key.mod & Alpha::Engine::KeyModifier::Shift))) break;
                    }
                    if (!graphActive || !graph_.handle(script_, event)) script_.input(event, window);
                }
            } else if (window && inspecting() && shortcuts) {
                using Alpha::Engine::Key;
                auto* f = stageField();
                if (f->active()) {
                    bool saving = std::ranges::any_of(events, [](auto& e) {
                        return e.key.scancode == Key::S && (e.key.mod & Alpha::Engine::KeyModifier::Control);
                    });
                    if (saving) {
                        if (f->finish()) {
                            syncOrigin();
                            dispatch(Cmd::SaveAll);
                        }
                    } else
                        f->handle(events, window);
                } else
                    for (auto& e : events) {
                        auto key = e.key.scancode;
                        if (!(e.key.mod & Alpha::Engine::KeyModifier::Control) || e.key.repeat) continue;
                        if (key == Key::Z || key == Key::Y)
                            dispatch(key == Key::Y || (e.key.mod & Alpha::Engine::KeyModifier::Shift)
                                         ? Cmd::Redo
                                         : Cmd::Undo);
                        if (key == Key::S) dispatch(Cmd::SaveAll);
                    }
                syncOrigin();
            } else if (window && !inspecting() && shortcuts)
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
        if (inspecting() && (play_.playing() || creator_.active || script_.active || page != document_.edit.page))
            closeStages();
        files_.beginFrame();
        if (custom) {
            auto h = frame.pane("Hierarchy");
            ui_.region(h, 0, 40, h.w, h.h + 63, [&] { hierarchy(h.w, h.h + 40); });
            auto p = frame.pane("Project");
            ui_.region(p, 0, 2, p.w, p.h + 25, [&] { project(p.w, 0, window); });
        } else {
            hierarchy(panels_.left, panels_.bottom);
            project(panels_.left, panels_.bottom, window);
        }
        styled_ = false;
        if (materialVersion_ != document_.history().head()) {
            materialVersion_ = document_.history().head();
            spriteLibrary_.clear();
            previewFailed_ = false;
            refresh = true;
        }
        navigation_.focus |= std::exchange(focusRequested_, false);
        const bool editing3D = visible && !play_.playing() && !graphActive && !asset_.active() && !widgets_ &&
                               (origin_ ? origin_->scene().spatial() : document_.edit.scene().spatial());
        if (!editing3D) {
            sceneView_.release();
            if (!asset_.active() || asset_.image()) tiles_.release();
        }
        if (visible) {
            const bool stage = inspecting();
            if (auto status = viewport(scene, header,refresh,dt); !status)
                return status;
            if (!stage && !play_.playing() && !asset_.active() && !DialogueGraph::editing(script_) &&
                !dialogue_.editing(script_) && previewEnabled_) {
                preview_.draw(runtime_.draw(), view_, [&](const char*) {
                    if (!previewFailed_ && !build_.running()) {
                        styled_ = true;
                        return true;
                    }
                    return false;
                });
                preview_.outline(ui_,view_);
            }
        } else {
            view_ = {0, 0, 1, 1};
            scale_ = 1;
            if (play_.playing())
                play_.view({0, 0, 1, 1});
        }
        auto terminalBox = custom ? frame.pane("Terminal") : Box{};
        const bool terminalVisible = terminalBox.w > 0 && terminalBox.h > 0;
        if (custom) {
            controls(frame);
            auto i = frame.pane("Inspector");
            ui_.region(i, panels_.right, 40, panels_.right + i.w, i.h + 63, [&] { inspector(window); });
            if (terminalDock)
                drawConsole(frame.pane("Console"), false, window);
            else
                showConsole(frame.pane("Console"), false, window);
            drawConsole(frame.pane("Output"), true, window);
            if (terminalVisible) {
                if (!dockedTerminal_ && !modal)
                    terminal_.activate();
                terminal_.draw(ui_, terminalBox, Editor::project.root);
            }
            auto historyBox = frame.pane("History");
            history_.draw(ui_, historyBox, document_, script_, !play_.playing(), [&] { restoreHistory(); });
            auto s = frame.pane("StatusBar");
            const bool overScene = ui_.hover(scene);
            ui_.region(s, 0, 0, s.w, 22, [&] { statusBar(overScene); });
        } else {
            inspector(window);
            console(panels_.left + 2, panels_.bottom + 2, panels_.right - panels_.left - 4, window);
            statusBar(ui_.hover(scene));
            panels_.draw(ui_);
        }
        dockedTerminal_ = terminalVisible;
        if (auto* field = stageField(); field && field->choosing()) {
            if (modal || play_.playing())
                field->cancel();
            else {
                ui_.mouse = pointer;
                ui_.gestures = gestures;
                if (!choosing) ui_.mouse.pressed = false;
                field->choices(ui_, choosing ? window : nullptr);
                if (choosing) {
                    ui_.mouse = {};
                    ui_.gestures = {};
                }
                syncOrigin();
            }
        }
        if (components_.choicesOpen()) {
            if (modal || play_.playing()) components_.closeChoices();
            else {
                ui_.mouse = pointer;
                ui_.gestures = gestures;
                if (!choosing) {
                    ui_.mouse.pressed = false;
                    ui_.gestures.rows = 0;
                }
                components_.drawChoices(ui_, document_, choosing ? window : nullptr,
                                        [&](InspectorField field, double value) { applyField(std::move(field), value); });
                if (choosing) {
                    ui_.mouse = {};
                    ui_.gestures = {};
                }
            }
        }
        if (auto status = panels_.finishPointer(window, custom, !modal && (numberHover_ || numberDrag_.active()));
            !status) report(std::move(status), {});
        if (!play_.playing() && !modal && !build_.running() && !inspecting()) {
            for (const auto& drop : ui_.gestures.files) {
                const auto file = std::filesystem::path(std::u8string_view(
                    reinterpret_cast<const char8_t*>(drop.path.data()), drop.path.size()));
                if (files_.accepts(drop.x, drop.y))
                    report(files_.importFile(file, drop.x, drop.y), "Copied file into project");
                else
                    dropAsset(file, visible && view_.contains(drop.x, drop.y), drop.x, drop.y);
            }
            if (const auto& file = files_.released(); !file.empty() && visible && ui_.hover(view_) &&
                AssetOpening::resolve(Editor::project.root, file, false, false, true).drag)
                dropAsset(file, true, ui_.mouse.x, ui_.mouse.y);
            if (!ui_.mouse.down && !pendingPreview_.empty()) {
                auto path = std::exchange(pendingPreview_, {});
                if (!ui_.hover(view_)) previewAsset(path);
            }
        }
        console_.finish();
        syncOrigin();
        terminal_.finish();
        diagnostic(console_.takeDiagnostic());
        if (auto status = input_.listen(window && ((stageField() && stageField()->active()) ||
                                                   terminal_.focused() || console_.focused() ||
                                                   script_.active || finder_.active() || files_.naming()),
                                        window);
            !status)
            report(std::move(status), {});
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
        if (finding) {
            ui_.mouse = pointer;
            ui_.gestures = gestures;
            finder_.draw(ui_, events, window, [&](const auto& hit, const auto& query, SearchOptions options) {
                browse(hit.path, true, query, hit.offset, options);
            }, [&](auto changes, auto direction) { return prepareProjectChanges(changes, direction); },
               [&](auto changes, auto direction) { finishProjectChanges(changes, direction); },
               [&] { return script_.drafts(); });
        } else if (modal && history_.open) {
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
        files_.drawDrag(ui_, pointer);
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

  public:
    Workspace(Runtime& runtime, std::filesystem::path path, PlayModules& modules)
        : runtime_(runtime), document_(std::move(path)), modules_(modules), play_(modules,Editor::project.root / "assets"), ui_(runtime) {}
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
        auto api = modules_.acquire();
        if (!api)
            return fail(api.error());
        if (catalog_.get() != api->get()) style_.reloadCompiled();
        catalog_ = *api;
        document_.catalog = catalog_.get();
        dialogue_.bind(catalog_.get());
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
};
}
