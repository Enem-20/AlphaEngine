#pragma once
#include "EditorProject.hpp"
#include "vcs/RevisionMenu.hpp"
#include "vcs/AccessHint.hpp"
#include "vcs/DirectCheckout.hpp"

#include "SceneController.hpp"
#include "LiveScene.hpp"
#include "ScenePalette.hpp"
#include "ScenePreview.hpp"
#include "InspectorEdit.hpp"
#include "ObjectInspector.hpp"
#include "InspectorController.hpp"
#include "MegaDriveInspector.hpp"
#include "AssetPreview.hpp"
#include "AssetOpening.hpp"
#include "ScriptInspector.hpp"
#include "SchemaCatalog.hpp"
#include "DialoguePreview.hpp"
#include "DialogueGraph.hpp"
#include "Build.hpp"
#include "WorkspaceBuilds.hpp"
#include "ProjectTests.hpp"
#include "CanvasConversion.hpp"
#include "PanelLayout.hpp"
#include "ComponentInspector.hpp"
#include "Creator.hpp"
#include "ComponentWorkflow.hpp"
#include "EditorStyle.hpp"
#include "HistoryPanel.hpp"
#include "Commands.hpp"
#include "WorkspaceDock.hpp"
#include "DebugTools.hpp"
#include "DebugGeometry.hpp"
#include "WorkspaceChrome.hpp"
#include "WorkspaceMenu.hpp"
#include "WorkspaceCommands.hpp"
#include "WorkspaceInput.hpp"
#include "ThemePicker.hpp"
#include "ExtensionPanel.hpp"
#include "ObjectTree.hpp"
#include "HierarchyMenu.hpp"
#include "FileTree.hpp"
#include "PlaySources.hpp"
#include "AssetReferences.hpp"
#include "ProjectAssets.hpp"
#include "ProjectSearch.hpp"
#include "StageEditors.hpp"
#include "StageInput.hpp"
#include "ShaderWatch.hpp"
#include "StudioTabs.hpp"
#include "LiveReload.hpp"
#include "LiveSources.hpp"
#include "SceneEdits.hpp"
#include "FieldInput.hpp"
#include <set>

namespace Editor {

class Workspace {
    friend struct WorkspaceChecks;
    Runtime& runtime_;
    PlayModules::Lease catalog_;
    Document document_;
    PlayModules& modules_;
    PlaySession play_;
    ViewportTabs tabs_;
    LiveScene liveScene_;
    bool showingPlay() const { return play_.playing() && tabs_.selected == ViewportTabs::Play; }
    bool playLocked() const {
        const auto session = play_.simulation();
        return session.recording || session.replaying || session.seeking;
    }
    void chooseView(ViewportTabs::Tab tab) {
        if (tab == ViewportTabs::Play && !play_.playing()) {
            dispatch(Cmd::TogglePlay);
            return;
        }
        tabs_.selected = tab;
        auto& view = objects().view;
        liveScene_.cancel(view);
        view.mouse.cancel();
        view.navigation = {};
        view.transform.cancel();
        view.canvasView.cancel();
        view.world.marquee().cancel();
    }
    Surface ui_;
    SceneEditing scene_{document_, ui_};
    HierarchyMenu hierarchyMenu_;
    AssetPreview asset_;
    PreviewTiles tiles_;
    std::filesystem::path pendingPreview_;
    std::filesystem::path graphMaterial_;
    ScriptInspector script_;
    DialoguePreview dialogue_;
    DialogueGraph graph_;
    Output output_;
    StreamCapture standard_, errors_;
    Build build_{output_};
    ShaderWatch shaders_;
    StudioTabs studio_;
    LiveReload live_;
    CanvasConversion conversion_;
    TextInput input_;
    DebugTools debug_;
    ConsoleDock dock_{ui_, output_, Editor::project.root, Editor::project.build / "editor.dock"};
    WorkspaceDock docks_{dock_, studio_};
    Commands commands_{output_, dock_.console()};
    std::string styleError_, previewError_, scriptInfo_;
    Creator creator_;
    EditorStyle style_;
    ThemePicker themes_{ui_};
    WorkspaceMenu menu_;
    ExtensionPanel extensions_;
    HistoryPanel history_;
    void restoreHistory() {
        closeStages();
        asset_.close();
        objects().tree.reset();
        refreshAt_ = {};
        inspector_.cancel();
        objects().view.canvasView.cancel();
        components_.reset();
        creator_.active = false;
        objects().view.reset();
    }
    bool previewEnabled_{true};
    std::string customFocus_, submitted_, answer_;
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
    PendingAttachment pending_;
    std::string pendingOrigin_;
    bool componentView_{};
    bool testing_{}, playAfterBuild_{}, focusRequested_{};
    int savedPage_{}, savedIndex_{};
    void restoreSelection() {
        document_.edit.page = savedPage_;
        select(savedIndex_);
    }
    std::string message_{"Ready"};
    int offset_{};
    FileTree files_{Editor::project.root, [this](auto paths) {
        for (const auto& path : paths)
            if (document_.usesFile(path) || studio_.contains(path))
                return Status(fail("The project uses " + path.filename().string()));
        return AssetReferences{}.check(Editor::project.root, paths, document_.edit, script_.drafts());
    }};
    AssetIndex assetIndex_;
    bool moduleOutdated_{};
    bool assetsBusy() const {
        return play_.playing() || debug_.code.session.active() || build_.running() || finder_.writing() ||
               componentFiles_.busy() || conversion_.running() || studio_.writing();
    }
    void acceptAssets(const AssetMovePlan& plan) {
        auto affected = [&](const auto& file) {
            return FileMoves::destination(plan.moves(), file) != file ||
                   std::ranges::find(plan.changes(), file, &ProjectChange::path) != plan.changes().end();
        };
        if (origin() && plan.links()) closeStages();
        stages_.closeFiles(affected);
        stages_.refreshAssets();
        if (asset_.active() && affected(asset_.path)) asset_.close();
        if (!pendingPreview_.empty() && affected(pendingPreview_)) pendingPreview_.clear();
        if (plan.links()) {
            spriteLibrary_.clear();
            shaders_.request();
            moduleOutdated_ = true;
        }
        components_.reset();
        refreshAt_ = {};
        ++materialVersion_;
        if (plan.external()) {
            files_.follow(plan.moves());
            script_.refresh();
            report({}, "Updated references to " + std::to_string(plan.moves().size()) + " externally moved assets");
        }
    }
    Status applyAssets(ProjectTreeModel& model, AssetMovePlan& plan) {
        if (plan.moves().empty()) return plan.commit(model);
        if (!stages_.readyToSave() || inspector_.numberDrag.active()) return fail("Finish editing before moving files");
        if (auto status = stages_.sync(document_); !status) return status;
        return ProjectAssets::apply(model, plan, document_, script_, [&](const auto& path) {
            return studio_.contains(path) || (asset_.slicing() && FileSelection::contains(path, asset_.path));
        }, [&](const auto& accepted) { acceptAssets(accepted); });
    }
    bool indexAssets(bool automatic = false) {
        return assetIndex_.update(files_, automatic,
            [&](auto& model, auto& plan) { return applyAssets(model, plan); },
            [&](Status status) { report(std::move(status), {}); });
    }
    Status saveScenes() {
        auto status = document_.save();
        if (status) files_.assetsChanged();
        return status;
    }
    Status relocateFiles(ProjectTreeModel& model, FileMoves::Batch moves) {
        if (assetsBusy()) return fail("Finish Play or the current project operation before moving files");
        if (!commit() || !script_.finishField()) return fail("Finish editing the current field first");
        AssetMovePlan plan;
        if (auto status = plan.prepare(model.root(), moves); !status) return status;
        return applyAssets(model, plan);
    }
    ComponentWorkflow componentFiles_;
    bool componentFocus_{};
    ProjectFinder finder_;
    AssetStages stages_;
    WorkspaceBuilds builds_;
    ProjectTests projectTests_;
    std::optional<BuildCleanup> cleanupOnExit_;
    StageField palette_;
    OriginStage* origin() {
        auto* editor = stages_.get<OriginEditor>();
        return editor && stages_.sceneNavigation() ? &editor->stage : nullptr;
    }
    SceneEditing& objects() {
        if (auto* stage = origin()) return stage->objects;
        return scene_;
    }
    Document& objectDoc() { return objects().document; }
    StageField* stageField() { return palette_.active() ? &palette_ : stages_.field(); }
    Vcs::RevisionMenu revisionMenu_;
    Vcs::DirectCheckout checkout_;
    std::optional<Vcs::SaveCheckout> accessHint_;
    std::filesystem::path objectPath() {
        if (auto* stage = origin()) return document_.originFile(stage->name);
        return document_.sceneFile();
    }
    std::filesystem::path inspectedPath() {
        if (script_.active) return script_.document().path;
        if (asset_.active()) return asset_.path;
        if (stages_.field()) {
            std::filesystem::path path;
            stages_.visitPanel([&](auto& editor) { path = editor.path(); });
            return path;
        }
        if (auto* widget = componentView_ && previewEnabled_ ? objects().preview.selected() : nullptr)
            return objects().preview.source(*widget).path;
        return objectPath();
    }
    bool editableScene() {
        return !Editor::project.files().active() || Editor::project.files().editable(objectPath());
    }
    bool requestEdit(const std::filesystem::path& path) {
        auto access = Editor::project.files().access(path);
        if (Vcs::AccessHint::writable(access)) return true;
        report(fail("Perforce read-only. " + access.path + " / " + std::string(Vcs::AccessHint::help(access))), {});
        return false;
    }
    void checkOut(const std::filesystem::path& path) {
        if (!path.empty()) report(checkout_.start(Editor::project.root, path), "Checking out " + path.filename().string());
    }
    std::vector<std::filesystem::path> revisionPaths_;
    void fileActions(std::vector<std::filesystem::path> paths, Vcs::FileAction action = Vcs::FileAction::None) {
        if (paths.empty() || assetsBusy()) return;
        if (paths.front().empty()) return report(fail("Save the scene before using version control"), {});
        if (action != Vcs::FileAction::None) {
            auto file = paths.front();
            if (action == Vcs::FileAction::Checkout && paths.size() == 1 && Editor::project.files().active())
                checkOut(file);
            else openStudio("VersionStudio", file, {action, std::move(paths)});
            return;
        }
        revisionPaths_ = std::move(paths);
        auto point = ui_.absolute({int(ui_.mouse.x), int(ui_.mouse.y), 1, 1});
        revisionMenu_.open(point.x, point.y);
    }
    bool contextOpen() const {
        auto* widget = stages_.get<WidgetEditor>();
        return files_.menuActive() || revisionMenu_.active() || hierarchyMenu_.active() || graph_.menuActive() || dock_.menuActive() ||
               (widget && widget->stage.menuActive());
    }
    void resetInspector() {
        inspector_.resetScroll();
        inspector_.cancel();
        components_.reset();
        palette_.cancel();
    }
    void syncStages() {
        if (auto result = stages_.sync(document_); !result) report(std::move(result), {});
    }
    bool inspecting() const { return stages_.active(); }
    void closeStages() {
        if (!inspecting()) return;
        if (auto* editor = stages_.get<OriginEditor>(); editor && !editor->blocked())
            scene_.view.copySettings(editor->stage.objects.view);
        if (origin() && inspector_.numberDrag.active()) inspector_.numberDrag.cancel(objectDoc());
        if (stages_.clear()) {
            resetInspector();
            scene_.preview.clearSelection();
        }
    }
    Scene& viewedScene() {
        if (auto* scene = stages_.scene()) return *scene;
        return document_.edit.scene();
    }
    void inspectUI(PreviewSource source, int ordinal = -1) {
        if (!script_.finishField()) return;
        if (!script_.active || script_.document().path != source.path) script_.browse(source.path);
        if (!script_.active || script_.document().path != source.path) return;
        auto next = std::make_unique<WidgetEditor>();
        next->stage.reader(script_.sources());
        if (auto status = next->stage.open(std::move(source), script_.document(), objects().view.area, ordinal); !status) {
            report(std::move(status), {});
            return;
        }
        objects().view.mouse.cancel();
        script_.hide();
        next->stage.bind([this](const auto& code) {
            script_.replaceAll(code);
            refreshAt_ = {};
        });
        stages_.open(std::move(next));
    }
    void inspectOrigin(const std::string& name) {
        if (stages_.blocked()) return;
        script_.hide();
        if (script_.active) return;
        auto next = std::make_unique<OriginEditor>(ui_);
        if (auto status = next->stage.open(document_, name); !status) {
            report(std::move(status), {});
            return;
        }
        closeStages();
        stages_.open(std::move(next));
        objects().view.copySettings(scene_.view);
        objects().view.mouse.cancel();
        creator_.active = false;
        resetInspector();
    }
    bool error_{};
    PanelLayout panels_;
    ComponentInspector components_;
    InspectorController inspector_{ui_, play_, components_, panels_};
    std::unique_ptr<MegaDriveInspector> megaDrive_{MegaDriveInspector::open(Editor::project)};
    static constexpr unsigned panel = Palette::panel, dim = Palette::muted;

    void report(Status status, std::string text) {
        error_ = !status;
        message_ = status ? std::move(text) : std::move(status).error();
        output_.post(Output::Editor, message_, error_ ? Output::Error : Output::Info);
    }
    void selectionChanged(std::vector<int> indices, int active, int anchor = -1) {
        asset_.close();
        if (!origin()) closeStages();
        creator_.active = false;
        script_.hide();
        resetInspector();
        objects().select(std::move(indices), active, anchor);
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
        auto change = objectDoc().edit.pick(index, control, shift, order);
        selectionChanged(std::move(change.indices), change.active, change.anchor);
    }
    void select(int index, bool toggle) {
        select(index, toggle, false, {});
    }
    void selectGroup(std::vector<int> indices, int active, int anchor = -1) {
        selectionChanged(std::move(indices), active, anchor);
    }
    static bool playSource(const std::filesystem::path& path) {
        return PlaySources::accepts(Editor::project.root, path);
    }
    void playEditing(bool playing) {
        chooseView(playing ? ViewportTabs::Play : ViewportTabs::Scene);
        files_.browseOnly(playing);
        script_.limitWrites(playing ? playSource : nullptr);
    }
    void stop() {
        debug_.stopPlay();
        liveScene_.cancel(objects().view);
        if (play_.playing() && !commit()) inspector_.cancel();
        auto result = play_.stop(runtime_);
        if (!play_.playing()) {
            inspector_.playEdits.clearHistory();
            liveScene_.clear();
        }
        playEditing(play_.playing());
        restoreSelection();
        ui_.reset();
        report(std::move(result), "Stopped");
    }
    void togglePlay(bool assetsReady = false) {
        if (!play_.playing() && inspector_.playEdits.pending()) return;
        if (inspector_.editingField() && !commit()) return;
        asset_.close();
        if (play_.playing()) {
            stop();
            return;
        }
        if (debug_.code.session.active()) {
            report(fail("Stop the debug game before Play"), {});
            return;
        }
        if (build_.running())
            return;
        if ((script_.active && script_.dirty()) || script_.modified(Editor::project.root / "assets/splines")) {
            report(fail("Save source changes before Play"), {});
            return;
        }
        if (!assetsReady && (assetsBusy() || !indexAssets())) return;
        if (!assetsReady && (moduleOutdated_ || LiveSources::scriptsChanged(
                Editor::project.root, Editor::project.build, document_.edit.data.scenes))) {
            auto status = build_.start();
            playAfterBuild_ = bool(status);
            report(std::move(status), "Updating game module before Play");
            return;
        }
        objects().view.mouse.cancel();
        closeStages();
        if (inspecting()) return;
        savedPage_ = document_.edit.page;
        savedIndex_ = document_.edit.index;
        select(savedIndex_);
        auto result = reloadModule();
        if (result) result = play_.play(runtime_, document_.edit.data, document_.edit.page, catalog_);
        if (result) playEditing(true);
        if (!result && play_.playing())
            stop();
        report(std::move(result), "Playing");
    }
    void addObject(bool child = false) {
        if (requestEdit(objectPath())) select(objects().edits.addObject(child));
    }
    void reparent(int child, int parent) {
        if (!requestEdit(objectPath())) return;
        auto changed = objects().edits.reparent(child, parent);
        if (!changed) report(fail(changed.error()), {});
        else if (*changed) select(child);
    }
    void reparent(const std::vector<int>& items, int parent) {
        if (!requestEdit(objectPath())) return;
        auto changed = objects().edits.reparent(items, parent);
        if (!changed)
            report(fail(changed.error()), {});
        else if (*changed)
            report({}, "Reparented " + std::to_string(items.size()) + " objects");
    }
    void eraseObject() { if (requestEdit(objectPath()) && objects().edits.eraseObject()) select(-1); }
    Status writeField(InspectorField field, auto&& value) {
        if (!play_.playing() && !editableScene()) return fail("Check out the scene or Origin before editing");
        if (play_.playing()) {
            if (playLocked()) return fail("End recording or replay before editing Play objects");
            auto& selection = document_.edit;
            auto* object = selection.object() && selection.page == play_.scene()
                ? play_.object(runtime_, selection.index) : nullptr;
            if (auto result = inspector_.playEdits.write(document_, object, field, value); !result) return result;
            report({}, "Updated in Play");
            return {};
        }
        auto result = InspectorEdit::apply(objectDoc(), std::move(field), std::forward<decltype(value)>(value));
        if (!result) return fail(result.error());
        if (*result) report({}, "Modified");
        return {};
    }
    void applyField(InspectorField field, auto&& value) {
        if (auto status = writeField(std::move(field), std::forward<decltype(value)>(value)); !status)
            report(std::move(status), {});
    }
    bool commit() {
        return inspector_.commit(objectDoc(), [&](const auto& field, const auto& value) { return writeField(field, value); },
                          [&](std::string_view key, const std::string& value) {
            if (key.starts_with("Sprite ")) {
                report(asset_.sprites.edit(key.substr(7), value), "Updated sprite");
            } else if (key == "LuaField") {
                submitted_ = std::exchange(customFocus_, {});
                answer_ = value;
            } else if (key == "File") {
                creator_.name = value;
            } else if (key == "Search") {
                components_.search(value);
            }
        });
    }

    void keyboard(auto& w) {
        using Alpha::Engine::Key;
        auto pressed = [&](Key key) { return w.isKeyPressed(key); };
        const bool ctrl = w.isKeyDown(Key::LeftCtrl) || w.isKeyDown(Key::RightCtrl);
        if (!inspector_.activeKey.empty()) {
            if (pressed(Key::Escape)) {
                if (inspector_.activeKey == "Search")
                    components_.reset();
                if (inspector_.activeKey == "LuaField")
                    customFocus_.clear();
                inspector_.cancel();
                return;
            }
            if (FieldInput::edit(inspector_.activeKey, inspector_.draft, inspector_.selectedText, w)) return;
            if (pressed(Key::Enter) || pressed(Key::NumpadEnter) || ui_.mouse.pressed || (ctrl && pressed(Key::S))) {
                if (!commit()) return;
            } else if (inspector_.invalid()) return;
            if (!ctrl)
                return;
        }
        const bool shift = w.isKeyDown(Key::LeftShift) || w.isKeyDown(Key::RightShift);
        const auto history = ctrl ? EditorKeys::pressedHistory(pressed, shift) : Cmd::None;
        if (asset_.active() && !play_.playing()) {
            if (pressed(Key::Escape) || (ctrl && pressed(Key::W))) asset_.close();
            else if (ctrl && pressed(Key::P)) dispatch(Cmd::TogglePlay);
            else if (ctrl && pressed(Key::S) && asset_.slicing()) saveSprite(false);
            else if (asset_.slicing() && history != Cmd::None)
                asset_.sprites.undo(history == Cmd::Redo);
            else if (!ctrl && pressed(Key::F)) asset_.reset();
            else if (!ctrl && asset_.slicing()) {
                for (auto key : {Key::Space, Key::Left, Key::Right, Key::Delete})
                    if (pressed(key)) asset_.sprites.shortcut(key);
            }
            return;
        }
        if (ctrl && pressed(Key::P)) dispatch(Cmd::TogglePlay);
        else if (play_.playing()) {
            if (history != Cmd::None) {
                dispatch(history);
                return;
            }
            if (!showingPlay() && !ctrl) {
                if (pressed(Key::Escape)) liveScene_.cancel(objects().view);
                else if (auto key = SceneShortcuts::direction(pressed); key != Key{})
                    select(objects().tree.navigate(objectDoc().edit, key));
                else objects().view.shortcut(pressed);
            }
            if (ctrl && !shift && pressed(Key::B)) dispatch(Cmd::Build);
            if (ctrl && pressed(Key::LeftBracket))
                play_.paused = !play_.paused;
            if (ctrl && pressed(Key::RightBracket))
                play_.paused = play_.step = true;
        } else if (ctrl && pressed(Key::Tab)) {
            creator_.active = false;
            script_.cycle(shift);
        } else if (ctrl && pressed(Key::S)) {
            if (shift || origin()) dispatch(Cmd::SaveAll);
            else report(saveScenes(), "Saved assets/scenes.json");
        } else if (ctrl && pressed(Key::D)) duplicate(shift);
        else if (ctrl && pressed(Key::B)) {
            dispatch(EditorKeys::workspace(Key::B, shift));
        } else if (pressed(Key::F2) && objectDoc().edit.object() && requestEdit(objectPath())) {
            inspector_.focusField(InspectorField::name(), objectDoc().edit.object()->name);
        } else if (pressed(Key::Escape)) {
            creator_.active = false;
            select(-1);
        } else if (history != Cmd::None) {
            dispatch(history);
        } else if (auto command = HierarchyMenu::shortcut(pressed, ctrl, shift);
                   command != HierarchyMenu::Action::None && stages_.sceneNavigation() && inspector_.activeKey.empty()) {
            hierarchyAction(command);
        } else {
            if (!ctrl) {
                if (auto key = SceneShortcuts::direction(pressed); key != Key{}) {
                    select(objects().tree.navigate(objectDoc().edit, key));
                    return;
                }
                if (objects().view.shortcut(pressed))
                    return;
            }
            if (pressed(Key::Delete))
                eraseObject();
        }
    }

    void beginCreate() {
        asset_.close();
        script_.hide();
        if (script_.active) return;
        creator_.choose(Creator::Component);
        inspector_.cancel();
    }
    void openSource(std::filesystem::path path, unsigned line = 0) {
        asset_.close();
        closeStages();
        creator_.active = false;
        inspector_.cancel();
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
    bool attach(Object& object, const ComponentAttachment::Component& entry) {
        if (!requestEdit(objectPath())) return false;
        auto status = ComponentAttachment::apply(objectDoc(), object, entry);
        if (status) refreshAt_ = {};
        const bool attached = bool(status);
        report(std::move(status), "Attached " + entry.type + " to " + object.name);
        return attached;
    }
    void create() {
        const auto kind = creator_.kind;
        if (kind == Creator::Component && components_.find(creator_.name)) {
            report(fail("Component already exists"), {});
            return;
        }
        auto& doc = objectDoc();
        unsigned slot = 0;
        if (kind == Creator::Screen)
            for (auto& object : doc.edit.scene().objects)
                for (auto& c : object.components)
                    slot += c.type.starts_with("UI/");
        Vec3 center{};
        if (kind == Creator::Spline) {
            auto& scene=doc.edit.scene();
            if (!scene.spatial()) return report(fail("Create a Camera3D in the scene first"), {});
            if (auto* obj=doc.edit.object(); obj && obj->spatial() && !obj->hasCamera())
                center=obj->placement().transform().position;
            else {
                auto eye=objects().view.world.camera().eye(scene.objects[scene.camera()]);
                center=Levels::Basis(eye.rotation).shift(eye.position,0,0,-5);
            }
        }
        if (auto result = creator_.save(slot, doc.edit.scene().name, center); !result) {
            report(std::move(result), {});
            return;
        }
        files_.assetsChanged();
        if (kind == Creator::Material && components_.materials.create)
            components_.materials.assign(doc, "materials/" + creator_.name + ".mat");
        components_.materials.close();
        creator_.active = false;
        if (!origin()) {
            if (kind == Creator::Material || kind == Creator::Style || kind == Creator::Spline) previewAsset(creator_.path());
            else openSource(creator_.path());
        } else {
            files_.refresh();
            script_.refresh();
            components_.reset();
        }
        if (kind == Creator::Spline) moduleOutdated_=true;
        if (kind == Creator::Graph || kind == Creator::Style || kind == Creator::Spline) {
            report({}, "Created " + creator_.name);
            return;
        }
        auto& edit = doc.edit;
        auto* object = edit.object();
        if (kind == Creator::Component || kind == Creator::Shader || kind == Creator::Material || kind == Creator::Palette) {
            auto status = build_.start();
            if (status && kind == Creator::Component && object) {
                pending_ = PendingAttachment::capture(doc, creator_.name);
                pendingOrigin_ = origin() ? origin()->name : "";
            }
            report(std::move(status), "Created " + creator_.name + " - building");
        } else {
            auto type = (kind == Creator::Screen ? "UI/" : "Lua/") + creator_.name + ".lua";
            if (object) attach(*object, {type, {}});
            else report({}, "Created " + type + " - select an object and use Add Component");
        }
    }
    bool componentHistoryFocused() const {
        return componentFocus_ && files_.active && !inspecting() && !document_.dirty && !script_.pending();
    }
    Status changeComponent(const std::filesystem::path& file, const std::filesystem::path& target, bool redo = false) {
        if (play_.playing() || finder_.writing() || inspecting()) return fail("Return to the scene before changing components");
        if (!target.empty() && components_.find(target.stem().string())) return fail("Component already exists");
        auto status = componentFiles_.begin(file, target, redo, script_, document_, build_);
        if (status) {
            inspector_.cancel();
            componentFocus_ = true;
        }
        return status;
    }
    void componentUndo(bool redo) {
        report(changeComponent({}, {}, redo), "Checking component changes");
    }
    void finishComponentBuild(Status status) {
        if (componentFiles_.recovering()) {
            if (status) status = reloadModule();
            report(componentFiles_.restored(std::move(status)), {});
            return;
        }
        if (status) {
            auto api = modules_.acquire();
            if (!api) status = fail(api.error());
            else if (status = componentFiles_.validate(**api); status) {
                document_.catalog = api->get();
                status = document_.load(true);
                if (status) {
                    restoreHistory();
                    bindModule(*api);
                    previewFailed_ = false;
                } else document_.catalog = catalog_.get();
            }
        }
        if (status) report(componentFiles_.accept(script_), "Component files and references updated");
        else {
            report(componentFiles_.recover(std::move(status), build_), "Restoring the previous game module");
            componentFocus_ = false;
        }
        files_.refresh();
    }
    void startDebug() {
        if (assetsBusy() || !save()) return;
        action("CodeDebugger");
        report(build_.debug(), "Building debug game");
    }
    void toggleBreakpoint() {
        if (!script_.active) return;
        const auto& doc = script_.document();
        debug_.code.session.markers.toggle(doc.path,doc.row(doc.cursor)+1);
        action("CodeDebugger");
    }
    void finishBuild() {
        auto status = build_.finish();
        if (build_.standalone() || build_.cleaning()) dock_.builds(build_.report());
        if (build_.debugging()) {
            action("CodeDebugger");
            if (status) status = debug_.code.session.start(Editor::project.root,GameBuildPlan::debugExecutable(Editor::project),
                                                          debug_.code.launch);
            report(std::move(status), "Started debug game");
            return;
        }
        if (build_.cleaning()) {
            report(std::move(status), "Build outputs cleaned");
            return;
        }
        if (componentFiles_.busy()) {
            finishComponentBuild(std::move(status));
            return;
        }
        if (build_.assetsOnly()) {
            status = shaders_.publish(runtime_, std::move(status));
            if (status) {
                previewFailed_ = false;
                stages_.refreshAssets();
            }
            report(std::move(status), "Resources reloaded");
            return;
        }
        if (build_.standalone()) {
            report(std::move(status), build_.releasing() ? "Releases ready in build/dist"
                                                        : std::string(buildTitle(build_.operation())) + " finished");
            return;
        }
        if (status) stages_.refreshAssets();
        if (play_.playing()) {
            if (!status) report(std::move(status), {});
            else replaceCode();
            return;
        }
        previewFailed_ = false;
        if (status) {
            auto updated = Editor::project;
            if (updated.readManifest()) Editor::project.lua = updated.lua;
            status = reloadModule();
            if (status) moduleOutdated_ = false;
        }
        if (std::exchange(playAfterBuild_, false) && status) {
            togglePlay(true);
            return;
        }
        auto pending = std::exchange(pending_, {});
        if (!status || pending.type.empty()) {
            report(std::move(status), "Game module ready");
            return;
        }
        auto* stage = origin();
        const bool sameTarget = stage ? stage->name == pendingOrigin_ : pendingOrigin_.empty();
        auto* object = sameTarget ? pending.resolve(objectDoc()) : nullptr;
        auto* source = components_.find(pending.type);
        if (source && object) attach(*object, source->value);
        else report({}, "Use Add Component to attach " + pending.type);
    }
    void build(bool game) {
        if (play_.playing()) {
            if (game) return;
            if (catalog_->reloadKey.empty()) {
                report(fail("C++ hot reload is disabled for this module"), {});
                return;
            }
            if (!commit() || (script_.active && !savePlaySources())) return;
            report(build_.start(), "Building C++ changes for Play");
            return;
        }
        if (save())
            report(build_.start(game), "Building " + (game ? Editor::project.name : Editor::project.target));
    }
    void newScene(bool spatial) {
        if (!requestEdit(document_.path())) return;
        closeStages();
        if (inspecting()) return;
        scene_.edits.newScene(spatial);
        objects().view.reset();
        select(spatial ? 0 : -1);
    }
    void deleteScene() {
        if (!requestEdit(document_.path())) return;
        if (inspecting() || !scene_.edits.deleteScene()) return;
        objects().view.reset();
        select(-1);
    }
    void duplicate(bool atCursor = false) {
        if (!requestEdit(objectPath())) return;
        auto& view = objects().view;
        std::optional<Object> placement;
        if (atCursor) {
            const auto* anchor = objectDoc().edit.object();
            if (!anchor || !ui_.hover(view.area) || view.transform.dragging() || view.navigation.moving())
                return report(fail("Select an object and point inside the scene"), {});
            placement.emplace();
            placement->parts = anchor->parts;
            view.placeNewObject(*placement, int(ui_.mouse.x), int(ui_.mouse.y));
        }
        auto index = objects().edits.duplicate(placement ? &*placement : nullptr, components_.sources());
        if (!index) report(fail(index.error()), {});
        else if (*index >= 0)
            selectionChanged(objectDoc().edit.selection(), *index);
    }
    bool savePlaySources() {
        if (script_.saveAll("Play sources saved")) return true;
        report(fail(script_.info), {});
        return false;
    }
    bool save() {
        if (play_.playing()) return savePlaySources();
        if (!commit()) return false;
        if (auto* field = stageField(); field && !field->finish()) return false;
        syncStages();
        if (!stages_.readyToSave()) return false;
        if (!assetsBusy() && !indexAssets()) return false;
        if (!script_.saveAll()) {
            report(fail(script_.info), {});
            return false;
        }
        const bool saveScene = document_.dirty;
        auto status = saveScene ? saveScenes() : Status{};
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
        inspector_.cancel();
        script_.hide();
        refreshAt_ = {};
        objects().view.reset();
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
        case Cmd::BuildAllReleases:
            if (!assetsBusy() && save()) {
                action("Output");
                report(build_.release(), "Building all releases for " + Editor::project.name);
            }
            break;
        case Cmd::TogglePlay: togglePlay(); break;
        case Cmd::Undo: case Cmd::Redo:
            if (play_.playing()) {
                if (liveScene_.dragging()) {
                    liveScene_.cancel(objects().view);
                    break;
                }
                if (playLocked()) {
                    report(fail("End recording or replay before changing Play history"), {});
                    break;
                }
                if (inspector_.editingField() && !commit()) break;
                auto& edits = inspector_.playEdits;
                const bool redo = command == Cmd::Redo;
                if (redo ? edits.canRedo() : edits.canUndo()) {
                    report(edits.undo(document_, [&](unsigned index) { return play_.object(runtime_, index); }, redo),
                           redo ? "Redid Play edit" : "Undid Play edit");
                }
                break;
            }
            if (!requestEdit(inspectedPath())) break;
            if (componentHistoryFocused() && componentFiles_.available(command == Cmd::Redo))
                componentUndo(command == Cmd::Redo);
            else if (inspecting()) {
                stages_.visit([&](auto& editor) {
                    if (auto status = editor.history(script_, command == Cmd::Redo); !status)
                        report(std::move(status), {});
                });
                syncStages();
            } else if (script_.active)
                script_.undo(command == Cmd::Redo);
            else document_.undo(command == Cmd::Redo);
            break;
        default: return false;
        }
        return true;
    }
    void openPlatforms(std::optional<BuildOperation> operation = {}, bool releases = false) {
        if (assetsBusy() || finder_.active() || history_.open || builds_.active()) return;
        if (script_.modified(Editor::project.root / "game.platforms.json"))
            return report(fail("Save platform settings in the code editor first"), {});
        if (!operation && (script_.modified(Editor::project.root / "game.releases.json") ||
                           script_.modified(Editor::project.root / "game.releases.cmake") ||
                           script_.modified(Editor::project.root / "game.megadrive.json")))
            return report(fail("Save release settings in the code editor first"), {});
        auto scene = document_.sceneFile();
        if (!scene.empty() && document_.edit.scene().spatial()) scene.clear();
        auto status = operation ? builds_.request(Editor::project, *operation)
                                : builds_.open(Editor::project, build_.report(), releases, std::move(scene));
        if (!status) return report(std::move(status), {});
        objects().view.mouse.cancel();
    }
    void platformsClosed(WorkspaceBuilds::Closed result) {
        megaDrive_ = MegaDriveInspector::open(Editor::project);
        if (result.releasesSaved)
            for (const auto* name : {"game.releases.json", "game.megadrive.json"})
                if (auto status = script_.fileRemoved(Editor::project.root / name); !status)
                    report(std::move(status), {});
        if (result.saved)
            if (auto status = script_.fileRemoved(Editor::project.root / "game.platforms.json"); !status)
                report(std::move(status), {});
        files_.refresh();
        if (result.cleanup && result.cleanup->exits()) {
            if (save()) {
                cleanupOnExit_ = std::move(result.cleanup);
                runtime_.requestQuit();
            }
        } else if (result.cleanup) {
            report(build_.clean(std::move(*result.cleanup)), "Cleaning build outputs");
        } else if (result.release) dispatch(Cmd::BuildAllReleases);
        else if (result.build) build(true);
    }
    void applyExtension(ExtensionCall& call) {
        inspector_.cancel();
        call.finish([&](InspectorField field, auto&& value) {
            applyField(std::move(field), std::forward<decltype(value)>(value));
        }, [&](std::string_view key) {
            extensions_.close();
            action(key);
        });
    }
    void openStudio(std::string_view key, const std::filesystem::path& file = {}, Vcs::FileIntent intent = {}) {
        if (assetsBusy()) {
            report(fail("Finish Play, debugging or the current build first"), {});
            return;
        }
        if (!commit()) return;
        if (auto s = studio_.open(key, file, components_.sources(), [this, versions = key == "VersionStudio"](const auto& path) {
            return script_.modified(path) || (versions && ((asset_.slicing() && path == asset_.path) ||
                (document_.dirty && document_.usesFile(path)) ||
                (origin() && origin()->blocked() && document_.originFile(origin()->name) == path)));
        }, catalog_, &document_, std::move(intent)); !s) report(std::move(s), {});
    }
    void action(std::string_view key) {
        if (key == "LiveReload") {
            live_.toggle();
            report({}, live_.enabled() ? "Live reload on for C++, Lua, UI and assets" : "Live reload off");
            return;
        }
        if (StudioHost::handles(key)) {
            openStudio(key);
            return;
        }
        if (debug_.show(key)) {
            docks_.show(DockSite::Bottom);
            dock_.activate("Debug");
            return;
        }
        if (dock_.relocated(key) && docks_.activate(key)) return;
        if (dock_.activate(key)) {
            docks_.show(DockSite::Bottom);
            return;
        }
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
            if (key == "Build" || key == "ReloadCode") dispatch(Cmd::Build);
            if (key == "Undo" || key == "Redo") dispatch(key == "Undo" ? Cmd::Undo : Cmd::Redo);
            if (key == "Files") {
                files_.active = true;
                files_.refresh();
            }
            if (key == "CloseFile") dispatch(Cmd::Close);
            if (key == "Save" && script_.active) dispatch(Cmd::SaveAll);
            if (key == "Pause")
                play_.paused = !play_.paused;
            if (key == "Step")
                play_.paused = play_.step = true;
            return;
        }
        if (editableScene() && extensions_.action(objectDoc(), key, [&](auto& call) { applyExtension(call); })) return;
        if (auto command = WorkspaceCommands::edit(key); command != Cmd::None)
            dispatch(command);
        else if (auto operation = WorkspaceCommands::maintenance(key))
            openPlatforms(operation);
        else if (auto kind = WorkspaceCommands::create(key)) {
            beginCreate();
            if (creator_.active) creator_.choose(*kind);
        } else if (key == "Theme")
            themes_.open();
        else if (key == "EditorUI")
            openStyle();
        else if (key == "SaveScene")
            report(saveScenes(), "Scene saved");
        else if (key == "ExportSchemas" && !build_.running())
            report(SchemaCatalog::shared().exportTo(Editor::project.root / "build/schemas"),
                   "JSON schemas exported to build/schemas");
        else if (key == "Reload" && !script_.dirty()) {
            megaDrive_ = MegaDriveInspector::open(Editor::project);
            report(document_.load(), "Reloaded assets/scenes.json");
            objects().view.reset();
            select(-1);
        } else if (key == "New")
            addObject();
        else if (key == "NewChild" && objectDoc().edit.object())
            addObject(true);
        else if (key == "Unparent" && objectDoc().edit.object())
            reparent(objectDoc().edit.index, -1);
        else if (key == "New2D" || key == "New3D")
            newScene(key == "New3D");
        else if (key == "DeleteScene")
            deleteScene();
        else if (key == "Delete")
            eraseObject();
        else if (key == "Duplicate")
            duplicate();
        else if (key == "Project" || key == "Scripts" || key == "Files" || key == "Refresh") {
            if (key == "Refresh") script_.refreshSymbols();
            if (key != "Refresh") {
                files_.active = key == "Files";
                script_.scripts = key == "Scripts";
            }
            files_.refresh();
            script_.refresh();
            components_.invalidate();
        } else if (key == "Expand")
            script_.wide = !script_.wide;
        else if (key == "Preview")
            previewEnabled_ = !previewEnabled_;
        else if (key == "AddComponent" && objectDoc().edit.object()) {
            if (!requestEdit(objectPath())) return;
            script_.hide();
            creator_.active = false;
            componentView_ = true;
            components_.open();
            inspector_.activeKey = "Search";
            inspector_.draft.clear();
        } else if (key == "Fit")
            objects().view.reset();
        else if (key == "Focus")
            focusRequested_ = true;
        else if (key == "Grid")
            objects().view.grid = !objects().view.grid;
        else if (key == "Snap")
            objects().view.snap = !objects().view.snap;
        else if (key == "Create")
            beginCreate();
        else if (key == "Platforms") openPlatforms();
        else if (key == "ReleaseSettings") openPlatforms({}, true);
        else if (key == "TestRunner" && !build_.running() && !play_.playing()) {
            std::vector<std::string> names;
            for (auto& scene : document_.edit.data.scenes) names.push_back(scene.name);
            projectTests_.open(Editor::project, std::move(names), document_.edit.page, document_.dirty);
        }
        else if (key == "Extensions") extensions_.open(objectDoc());
        else
            report(fail("Unavailable editor action - " + std::string(key)), {});
    }
    void toolbar() {
        const int mid = std::max(322, ui_.width / 2);
        const bool edit = !play_.playing();
        ui_.fill({0, 0, ui_.width, 38}, Palette::background);
        if (ui_.width >= 900) ui_.text({6, 6, 110, 26}, "AlphaEngine", Palette::text, true);
        const Box menu{ui_.width >= 900 ? 120 : 6, 6, 222, 26};
        menu_.bar(ui_, menu, mid - 90 - menu.x - menu.w);
        style_.toolbar(ui_, mid + 105, ui_.width - 204, edit, [&](auto key) { action(key); });
        const bool toggle = ui_.button({mid - 90, 6, 60, 26}, edit ? "Play" : "Stop", !edit, !edit || !build_.running());
        if (ui_.button({mid - 29, 6, 60, 26}, play_.paused && !edit ? "Resume" : "Pause", play_.paused && !edit, !edit))
            play_.paused = !play_.paused;
        if (ui_.button({mid + 32, 6, 60, 26}, "Step", false, !edit))
            play_.paused = play_.step = true;
        if (ui_.width > mid + 320) {
            WorkspaceChrome::navigation(ui_, {ui_.width - 194, 6, 56, 26}, script_, edit);
            ui_.text({ui_.width - 130, 0, 120, 38},
                     !play_.playing() ? Editor::project.name.c_str()
                          : std::string(play_.name()) + "   /   Frame " + std::to_string(play_.frames),
                     dim);
        }
        if (toggle) dispatch(Cmd::TogglePlay);
    }

    void hierarchyAction(HierarchyAction command, std::optional<HierarchyMenu::Point> placement = {}) {
        using Action = HierarchyAction;
        auto& edit = objectDoc().edit;
        if (writesHierarchy(command) && !requestEdit(objectPath())) return;
        switch (command) {
        case Action::None: return;
        case Action::TogglePlayActive:
        case Action::ResetPlayPose: {
            if (!play_.playing() || edit.page != play_.scene() || !edit.object()) return;
            if (playLocked()) {
                report(fail("End recording or replay before editing Play objects"), {});
                return;
            }
            auto* live = play_.object(runtime_, edit.index);
            if (!live) return;
            if (command == Action::TogglePlayActive) {
                report(inspector_.playEdits.setActive(document_, live, !live->active()), "Changed for this Play session");
                return;
            }
            const auto original = live->transform();
            const auto* source = edit.object();
            const auto pose = source->placement().transform();
            auto& transform = live->transform();
            transform.position.x = pose.position.x;
            transform.position.y = pose.position.y;
            transform.rotation.z = pose.rotation.z;
            if (source->spatial()) {
                transform.position.z = pose.position.z;
                transform.rotation = pose.rotation;
                if (!source->parts.legacyCamera) transform.scale = pose.scale;
            }
            auto result = inspector_.playEdits.capturePose(document_, live, &original);
            if (!result) live->transform() = original;
            report(std::move(result), "Restored the scene pose");
            return;
        }
        case Action::KeepPose:
            if (play_.playing() && edit.page == play_.scene() && edit.object())
                report(inspector_.playEdits.capturePose(document_, play_.object(runtime_, edit.index)),
                       "Captured current pose. Review changes on Stop.");
            return;
        case Action::Pyramid:
        case Action::PointLight:
        case Action::ReflectionProbe: {
            if (!placement) return;
            auto item = ScenePalette::create(command);
            objects().view.placeNewObject(item, placement->x, placement->y);
            auto result = ScenePalette::insert(objects().edits, std::move(item));
            if (result) select(*result);
            else report(fail(result.error()), {});
            return;
        }
        case Action::New:
        case Action::Empty2D:
        case Action::Empty3D: {
            std::optional<bool> empty;
            if (command != Action::New) empty = command == Action::Empty3D;
            const int index = objects().edits.addObject(false, empty);
            if (placement) objects().view.placeNewObject(edit.scene().objects[index], placement->x, placement->y);
            select(index);
            return;
        }
        case Action::Child:
            if (edit.object()) addObject(true);
            return;
        case Action::SelectParent:
            if (auto* object = edit.object())
                if (int parent = edit.scene().indexOf(object->parent); parent >= 0) select(parent);
            return;
        case Action::Focus: focusRequested_ = true; return;
        case Action::ResetView: action("Fit"); return;
        case Action::ToggleGrid: action("Grid"); return;
        case Action::ToggleSnap: action("Snap"); return;
        case Action::AddComponent: action("AddComponent"); return;
        case Action::NewScene2D: newScene(false); return;
        case Action::NewScene3D: newScene(true); return;
        case Action::RenameScene: inspector_.focusField(InspectorField::sceneName(), edit.scene().name); return;
        case Action::DeleteScene: deleteScene(); return;
        case Action::ViewUI:
        case Action::IsolateUI:
        case Action::OpenSource: {
            auto& preview = objects().preview;
            if (auto* item = preview.selected()) {
                auto source = preview.source(*item);
                if (command == Action::OpenSource) openSource(source.path);
                else inspectUI(std::move(source), command == Action::IsolateUI ? preview.ordinal() : -1);
            }
            return;
        }
        case Action::Rename: inspector_.focusField(InspectorField::name(), edit.object()->name); return;
        case Action::Duplicate: duplicate(); return;
        case Action::Detach:
            if (edit.object() && !objects().edits.protectedSelection()) reparent(edit.selection(), -1);
            return;
        case Action::Delete: eraseObject(); return;
        case Action::ViewOrigin: {
            const auto name = edit.object()->origin;
            inspectOrigin(name);
            return;
        }
        case Action::CreateOrigin:
            originResult(Origin::create(document_), "Created Origin in assets/origins");
            return;
        case Action::ApplyOrigin:
            originResult(Origin::apply(document_), "Updated all instances - Save to write Origin");
            return;
        case Action::RevertOrigin:
            originResult(Origin::insert(document_, edit.object()->origin, true), "Restored Origin");
            return;
        case Action::UnpackOrigin:
            originResult(Origin::unpack(document_), "Unpacked Origin");
            return;
        }
    }
    void hierarchy(int width, int bottom) {
        if (stages_.visitPanel([&](auto& editor) {
            if constexpr (requires { editor.hierarchy(ui_, width, bottom); }) editor.hierarchy(ui_, width, bottom);
            else editor.hierarchy(ui_, width, bottom, shaders_.sources());
        })) return;
        const auto* selected = objectDoc().edit.object();
        const bool references = ui_.mouse.pressed && selected && components_.hasObjectReferences(*selected);
        const int dragged = objects().tree.draw(
            ui_, width, bottom, objectDoc(), !play_.playing(),
            [&](int i, bool control, bool shift, const std::vector<int>& order) {
                select(i, control, shift, order);
                if (i >= 0 && !control && !shift && ui_.gestures.twice && !showingPlay())
                    objects().view.navigation.focus = true;
            },
            [&](int x, int y) { hierarchyMenu_.open(x, y, objects().edits); },
            [&](const std::vector<int>& items, int parent) { reparent(items, parent); },
            objects().edits.rootIndex, objects().edits.hiddenId, play_.playing() ? playLocked() : !editableScene(), references);
        components_.dragObject(dragged);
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
        auto key = asset_.sprites.save(Editor::project.root / "assets",
                                       Editor::project.build / "bin/assets",
                                       [&](const auto& path) { return script_.modified(path); },
                                       [&](const auto& path) { return runtime_.invalidateResource(path); },separate);
        if (!key) { report(fail(key.error()), {}); return; }
        files_.assetsChanged();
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
        inspector_.cancel();
        components_.reset();
        objects().view.mouse.cancel();
        const auto assets = Editor::project.root/"assets";
        if (AssetStages::forFile(path, assets, [&]<class T> {
            asset_.close();
            script_.browse(path);
            if (!script_.active || script_.document().path != path) return;
            auto editor = std::make_unique<T>();
            if (auto s = editor->stage.open(script_.document(), [this](const auto& code) {
                    script_.replaceAll(code);
                    if constexpr (std::same_as<T,SplineEditor>) moduleOutdated_=true;
                }); !s) {
                report(std::move(s), {});
                return;
            }
            script_.hide();
            stages_.open(std::move(editor));
        })) return;
        if (ModelImport::image(path)) {
            auto key = AssetImport::importImage(runtime_,path,assets,Editor::project.build/"bin/assets");
            if (!key) { report(fail(key.error()),{}); return; }
            if (assets/ *key != path) files_.assetsChanged();
            report(asset_.open(runtime_,assets/ *key,assets),"Preview " + *key);
        } else if (auto result = asset_.open(runtime_,path,assets); !result)
            report(fail(result.error()), {});
    }
    void findProject(bool content, bool replace = false) {
        if (play_.playing() || finder_.writing() || !script_.finishField()) return;
        if (auto* field = stageField(); field && !field->finish()) return;
        if (!inspector_.activeKey.empty()) commit();
        if (!inspector_.activeKey.empty()) return;
        const auto& doc = script_.document();
        auto selection = !finder_.active() && script_.active &&
                         std::max(doc.cursor,doc.anchor) - std::min(doc.cursor,doc.anchor) <= 256
            ? doc.selection() : std::string{};
        finder_.open(content, content ? script_.drafts() : ProjectSearch::Drafts{}, std::move(selection), replace);
        objects().view.mouse.cancel();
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
        auto changed = [&](const auto& path) {
            return std::ranges::find(changes, path, &ProjectChange::path) != changes.end();
        };
        if (auto status = stages_.reloadFiles(script_.document(), changed); !status) report(std::move(status), {});
        if (changed(Editor::project.root / "game.megadrive.json"))
            megaDrive_ = MegaDriveInspector::open(Editor::project);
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
        if (play_.playing() && !playSource(path))
            return report(fail("Only C++, Lua and UI sources can be opened during Play"), {});
        auto request = AssetOpening::resolve(Editor::project.root,path,fromSearch,!query.empty(),
                                                !build_.running() && !play_.playing(), AssetStages::supports);
        using Kind=AssetOpening::Kind;
        if (request.kind==Kind::Invalid) { files_.refresh(); return; }
        if (!fromSearch && !ui_.gestures.shift && request.kind!=Kind::TooLarge) {
            if (studio_.has("DialogueStudio", path)) {
                openStudio("DialogueStudio", path);
                return;
            }
            if (auto key=StudioHost::command(path); !key.empty()) {
                openStudio(key,path);
                return;
            }
        }
        if (request.kind == Kind::Origin && origin() && ui_.gestures.shift) {
            auto name = path.lexically_relative(Editor::project.root / "assets/origins").generic_string();
            report(origin()->insert(name), "Added nested Origin");
            return;
        }
        closeStages();
        if (request.kind==Kind::Preview) { pendingPreview_=path; return; }
        asset_.close();
        switch(request.kind) {
        case Kind::Origin:
            inspectOrigin(path.lexically_relative(Editor::project.root / "assets/origins").generic_string());
            break;
        case Kind::Text:
            creator_.active = false;
            inspector_.cancel();
            script_.browse(path, query, offset, options);
            break;
        case Kind::Info: report({},std::move(request.message)); break;
        case Kind::TooLarge: report(fail("File is too large to open"),{}); break;
        default: break;
        }
    }
    void dropAsset(const std::filesystem::path& file, bool place, float x, float y) {
        if (place && !requestEdit(objectPath())) return;
        if (ModelImport::image(file)) {
            previewAsset(file);
            return;
        }
        auto& doc = objectDoc();
        auto& edit = doc.edit;
        const auto assets=Editor::project.root/"assets";
        const auto relative=file.lexically_relative(assets).generic_string();
        if (place && relative.starts_with("origins/") && originName(relative.substr(8))) {
            auto name = relative.substr(8);
            if (auto* stage = origin()) report(stage->insert(name), "Added nested Origin");
            else originResult(Origin::insert(doc, name, false, ui_.gestures.shift ? edit.index : -1), "Added Origin");
            return;
        }
        if (place && !relative.empty() && materialPath(relative) && edit.object() && edit.object()->renderable()) {
            doc.store("Assign material");
            edit.object()->material=relative;
            select(edit.index);
            report({},"Assigned "+relative);
            return;
        }
        auto path=AssetImport::import(runtime_,file,assets,Editor::project.build/"bin/assets");
        if (!path) {report(fail(path.error()),{});return;}
        files_.assetsChanged();
        if (path->parts.empty()) {
            std::string key;
            if (path->key.ends_with(".mat")) key = path->key;
            else if (path->paints.size() == 1) key = path->paints.begin()->second;
            if (place && !key.empty() && edit.object() && edit.object()->renderable()) {
                doc.store("Assign material");
                edit.object()->material = key;
                select(edit.index);
            }
            report({}, "Imported " + path->key + "   " + path->warning);
            return;
        }
        if (!place || DialogueGraph::editing(script_)) {
            report({},"Imported "+path->key+"   Drag from Files to a scene");
            return;
        }
        Vec3 point{};
        if (const int index = edit.scene().camera(); index >= 0) {
            const auto& camera = edit.scene().objects[index];
            point = TransformTool::point(objects().view.world.camera().eye(camera), camera, objects().view.area, x, y);
        }
        doc.store("Add model " + Authoring::ModelPlacement::nameOf(*path));
        if (!origin()) SceneEdits::ensureCamera(edit.scene());
        const int index = Authoring::ModelPlacement::add(edit.scene(), *path, point);
        const int parent = objects().edits.rootIndex;
        if (parent >= 0 && index >= 0) edit.scene().objects[index].parent = edit.scene().objects[parent].id;
        select(index);
        focusRequested_=true;
        report({}, "Added " + path->key + " (" + std::to_string(path->parts.size()) + " parts) " + path->warning);
    }
    void projectFiles(Window* window, std::optional<Box> pane) {
        auto within = [](const auto& path, const auto& file) {
            auto relative = file.lexically_relative(path);
            return !relative.empty() && *relative.begin() != "..";
        };
        auto modifiedFile = [&](const auto& path) {
            return (asset_.slicing() && within(path, asset_.path)) || script_.modified(path);
        };
        auto closePreview = [&](const auto& path) {
            stages_.closeFiles([&](const auto& file) { return within(path, file); });
            if (asset_.active() && within(path, asset_.path)) asset_.close();
            if (within(path, pendingPreview_)) pendingPreview_.clear();
        };
        auto locked = [&](const auto& path) {
            if (AssetMovePlan::fixed(path.lexically_relative(Editor::project.root).generic_string())) return true;
            if (!Editor::project.files().active()) return false;
            std::error_code ec;
            return !std::filesystem::is_directory(path, ec) &&
                   !SaveCheckout::writable(Editor::project.files().access(path).state);
        };
        auto open = [&](const auto& path) { browse(path); };
        auto result = [&](Status status) {
            report(std::move(status), componentFiles_.busy() ? "Checking component changes" : "File operation complete");
        };
        auto moved = [&](auto& model, FileMoves::Batch moves) { return relocateFiles(model, moves); };
        if (pane) {
            files_.draw(ui_, pane->w, pane->y, window, modifiedFile, locked, open, result, moved,
                        [&](const auto& path) { closePreview(path); return script_.fileRemoved(path); },
                        [&](const auto& file, const auto& target) { return changeComponent(file, target); });
        } else {
            files_.drawMenu(ui_, window, modifiedFile, locked, open, result, moved,
                            [&](const auto& paths, auto format) {
                                report(conversion_.start(output_, paths, format), "Converting UI");
                            }, [&](const auto& paths, auto action) { fileActions(paths, action); });
        }
    }

    void project(int width, int bottom, Window* window) {
        auto& edit = document_.edit;
        auto& scenes = edit.data.scenes;
        ui_.fill({0, bottom + 2, width, ui_.height - bottom - 25}, panel);
        const bool idle = !play_.playing();
        const bool scripts = idle && script_.scripts && !files_.active;
        const bool files = files_.active;
        const bool narrow = width < 260;
        const int createWidth = width < 204 ? 25 : narrow ? 55 : 76;
        const int tabs = std::min(174, width - createWidth - 12);
        const int first = tabs * 34 / 100;
        const int second = tabs * 70 / 100;
        if (ui_.button({width - createWidth - 4, bottom + 5, createWidth, 22},
                       width < 204 ? "+" : narrow ? "Create" : "+ Create", creator_.active,
                       idle && !build_.running()))
            beginCreate();
        if (ui_.button({4, bottom + 5, first - 2, 22}, "Scenes", !files && !scripts))
            files_.active = script_.scripts = false;
        if (ui_.button({4 + first, bottom + 5, second - first - 2, 22}, "Scripts", scripts, idle)) {
            files_.active = false;
            script_.scripts = true;
            script_.refresh();
        }
        if (ui_.button({4 + second, bottom + 5, tabs - second, 22}, "Files", files)) {
            files_.active = true;
            files_.refresh();
        }
        if (files_.active) {
            int fileTop = bottom + 31;
            if (!idle) {
                if (script_.active) {
                    if (ui_.button({4, fileTop, width - 8, 22}, "Back to game   Ctrl+W")) dispatch(Cmd::Close);
                } else ui_.text({5, fileTop, width - 10, 22}, "Open C++, Lua or UI", dim);
                fileTop += 25;
            } else if (componentFiles_.available(false) || componentFiles_.available(true)) {
                const int half = (width - 10) / 2;
                for (bool redo : {false, true})
                    if (ui_.button({redo ? 6 + half : 4, fileTop, half, 22}, redo ? "Redo files" : "Undo files",
                                   false, !build_.running() && componentFiles_.available(redo)))
                        componentUndo(redo);
                fileTop += 24;
            }
            projectFiles(window, Box{0, fileTop, width, 0});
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
        const bool context = idle && (ui_.gestures.pressed & RightButton) &&
                             ui_.hover({0, bottom + 32, width, footer - bottom - 32});
        bool rowMenu = false;
        offset_ += ui_.scroll({0, bottom, width, ui_.height - bottom - 23});
        offset_ = std::clamp(offset_, 0, std::max(0, int(scenes.size()) - rows));
        for (int i = offset_; i < std::min(int(scenes.size()), offset_ + rows); ++i) {
            Box row{5, bottom + 32 + (i - offset_) * 22, width - 10, 22};
            if (ui_.button(row, scenes[i].name, edit.page == i, idle) || (context && ui_.hover(row))) {
                closeStages();
                if (inspecting()) return;
                edit.page = i;
                objects().view.reset();
                objects().tree.reset();
                select(-1);
                rowMenu = context;
            }
        }
        if (context && !stages_.blocked()) {
            const auto point = ui_.absolute({int(ui_.mouse.x), int(ui_.mouse.y), 0, 0});
            hierarchyMenu_.openScenes(point.x, point.y, document_, rowMenu);
        }
        if (int(scenes.size()) > rows) {
            const int page = std::min(50, (width - 2 * tab - 12) / 2);
            if (ui_.button({5, footer, page - 2, 22}, page < 43 ? "<" : "Prev"))
                offset_ -= rows;
            if (ui_.button({5 + page, footer, page - 2, 22}, page < 43 ? ">" : "Next"))
                offset_ += rows;
        }
    }

    void originResult(Status result, const std::string& message) {
        if (result) {
            closeStages();
            select(document_.edit.index);
            objects().tree.reset();
            files_.assetsChanged();
            refreshAt_ = {};
        }
        report(std::move(result), message);
    }
    void inspector(Alpha::Engine::Window* window) {
        if (creator_.active || play_.playing()) return inspectorBody(window);
        const int x = panels_.right, width = ui_.width - x;
        const Box header{x, 40, width, 30};
        const bool context = (ui_.gestures.pressed & RightButton) && ui_.hover(header);
        if (!Editor::project.files().active()) {
            inspectorBody(window);
            if (context) fileActions({inspectedPath()});
            return;
        }
        const auto path = inspectedPath();
        const auto access = Editor::project.files().access(path);
        const bool writable = Vcs::AccessHint::writable(access);
        const bool draft = access.state == Vcs::SaveState::Draft;
        const bool local = access.localSave;
        const int bar = local ? 52 : 30;
        ui_.fill({x,40,width,bar}, Palette::inset);
        const int right = ui_.width;
        const bool show = local && width >= 222;
        const Box label{x,40,width - (show ? 165 : 64),30};
        Vcs::AccessHint::icon(ui_, {x+3,40,21,30}, access);
        ui_.text({x+26,41,label.w-26,28}, Vcs::AccessHint::title(access),
                 writable && !draft ? Palette::heading : Palette::warning);
        if (ui_.hover(label)) accessHint_ = access;
        if (local) {
            const bool conflict = !access.syncing && !Vcs::AccessHint::canCheckout(access);
            const Box tip{x+7,70,width-12,20};
            ui_.text(tip, Vcs::AccessHint::saveHint(access), draft || conflict ? Palette::warning : Palette::muted);
            if (ui_.hover(tip)) accessHint_ = access;
            if (show && ui_.button({right-161,43,98,23}, conflict ? "Review" : Vcs::AccessHint::checkoutLabel(access),
                                    false, !access.syncing && !assetsBusy() && !checkout_.running())) {
                if (conflict) openStudio("VersionStudio", path, {draft ? Vcs::FileAction::Drafts : Vcs::FileAction::Compare, {path}});
                else checkOut(path);
            }
        }
        if (context || ui_.button({right-59,43,53,23}, "VCS v", false, !assetsBusy())) fileActions({path});
        ui_.region({x,40+bar,width,ui_.height-63-bar}, x,40,ui_.width,ui_.height-bar,[&] {
            // Keep scrolling, selection and preview controls live while protecting edit controls.
            if (!script_.active && (!writable || (!stages_.field() && !asset_.active() && !editableScene()))) {
                bool navigation = stages_.field() ? ui_.mouse.y < 128 :
                    !asset_.active() && (ui_.mouse.y < 69 || (origin() && ui_.mouse.y < 135 && ui_.mouse.x >= x+width/2));
                if (megaDrive_ && megaDrive_->expanded() && !stages_.active() && !asset_.active() &&
                    !creator_.active && !play_.playing() &&
                    !(componentView_ && previewEnabled_ && objects().preview.selected()))
                    navigation = true;
                if (!navigation) {
                    ui_.mouse.pressed = ui_.mouse.down = ui_.mouse.released = false;
                    ui_.gestures.pressed = ui_.gestures.held = 0;
                }
            }
            inspectorBody(window);
        });
    }
    void inspectorBody(Alpha::Engine::Window* window) {
        auto& doc = objectDoc();
        if (creator_.active) {
            if (creator_.draw(
                    ui_, panels_.right + 12, ui_.width - panels_.right - 24, inspector_.activeKey,
                    [&](int y, auto label, auto value) { inspector_.field(y, label, value); },
                    doc.edit.object() != nullptr, build_.running()))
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
        auto& e = doc.edit;
        const bool edit = !play_.playing();
        const int x = panels_.right + 12, w = ui_.width - panels_.right - 24;
        ui_.fill({panels_.right, 40, ui_.width - panels_.right, ui_.height - 63}, panel);
        if (asset_.active() && edit) {
            asset_.inspector(ui_, x, w,
                [&](int y, auto label, auto value, auto key) { inspector_.field(y, label, value, key); },
                [&](bool add,bool separate=false) { saveSprite(add,separate); },
                [&](const auto& key) { openSource(Editor::project.root/"assets"/key); },
                [&](bool alpha) { sliceSprite(alpha); });
            return;
        }
        if (edit && stages_.field()) {
            StageInspector panel{ui_, x, w};
            auto contexts = std::tuple{SplineEditor::Inspector{script_}, StyleEditor::Inspector{script_}, MaterialEditor::Inspector{script_},
                                       WidgetEditor::Inspector{document_, !stages_.scene() && !build_.running()}};
            StageActions actions{
                [&](std::filesystem::path path) { openSource(std::move(path)); },
                [&](const std::string& type) {
                    auto* owner = e.object();
                    if (!owner || !attach(*owner, {type, {}})) return;
                    closeStages();
                    componentView_ = true;
                    components_.reveal(*owner, type);
                },
                [&](const auto& path) {
                    openStudio("ShaderStudio",path);
                    if (studio_.has("ShaderStudio", path)) graphMaterial_=path;
                }};
            stages_.visitPanel([&]<class T>(T& editor) {
                editor.inspect(panel, std::get<typename T::Inspector>(contexts), actions);
            });
            return;
        }
        auto* stage = origin();
        const auto* widget = edit && componentView_ && previewEnabled_ ? objects().preview.selected() : nullptr;
        if (megaDrive_ && edit && !stage && !widget) {
            int selected = -1;
            const bool dragging = inspector_.numberDrag.active() || objects().dragging();
            if (megaDrive_->draw(ui_, doc, x, w, dragging, selected)) {
                if (selected >= 0) select(selected);
                return;
            }
        } else ui_.text({x, 40, w - 135, 26}, stage ? "Origin" : "Inspector");
        if (stage && stage->blocked()) {
            stage->resolve(ui_, document_, x, w);
            return;
        }
        if (widget) {
            const auto& source = objects().preview.source(*widget);
            ui_.text({x, 70, w, 23}, widget->components, Palette::heading);
            ui_.text({x, 94, w, 22}, widget->text.empty() ? source.path.filename().string() : widget->text);
            if (ui_.button({x, 120, w / 2 - 2, 24}, "Isolate")) inspectUI(source, objects().preview.ordinal());
            if (ui_.button({x + w / 2, 120, w - w / 2, 24}, "View UI")) inspectUI(source);
            if (!source.owner) {
                if (ui_.button({x, 154, w, 24}, "Open " + source.path.filename().string()))
                    openSource(source.path);
                return;
            }
        } else if (stage) {
            ui_.text({x, 72, w, 24}, stage->name + "  /  edits apply to all", Palette::heading);
            if (ui_.button({x, 110, w / 2 - 2, 23}, "Add to scene")) {
                originResult(Origin::insert(document_, stage->name), "Added Origin");
                return;
            }
            if (ui_.button({x + w / 2, 110, w / 2, 23}, "Back to scene")) {
                closeStages();
                return;
            }
        } else {
            inspector_.textField(78, InspectorField::sceneName(), e.scene().name);
            if (ui_.button({x, 110, w, 23}, "Delete Scene", false, edit && e.data.scenes.size() > 1))
                deleteScene();
        }
        auto* o = e.object();
        if (!o) {
            if (stage) ui_.text({x, 160, w, 24}, "No selection", dim);
            else {
                inspector_.numericField(doc, 160, InspectorField::canvasWidth(), e.scene().canvasWidth, InspectorNumber::integer(1));
                inspector_.numericField(doc, 190, InspectorField::canvasHeight(), e.scene().canvasHeight, InspectorNumber::integer(1));
            }
            return;
        }
        const bool protectedSelection = objects().edits.protectedSelection();
        if (e.selectedIds.size() > 1 && e.selection().size() > 1) {
            const int bottom = o->spatial() ? 652 : ObjectTransformLayout::selectionBottom2D + (edit ? 0 : 30);
            inspector_.body(x, w, bottom, [&] {
                auto status = inspector_.group(doc, x, w, edit, protectedSelection, [&] { duplicate(); }, [&] { eraseObject(); });
                if (!status) report(std::move(status), {});
            });
            return;
        }
        auto* object = edit ? nullptr : play_.object(runtime_, e.index);
        if (!edit && !object) {
            ui_.text({x, 160, w, 24}, "Object destroyed", dim);
            return;
        }
        auto& materials = components_.materials;
        if (materials.draw(ui_, doc, x, w, edit)) {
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
            browse(Editor::project.root / std::exchange(materials.requested, {}));
            return;
        }
        if (ui_.button({x + w - 134, 41, 134, 24}, componentView_ ? "Object" : "Components", componentView_)) {
            componentView_ = !componentView_;
            components_.reset();
        }
        if (componentView_) {
            componentList({x, w, 154}, object);
            return;
        }
        ObjectInspector panel{ui_, inspector_, components_, x, w};
        auto command = panel.draw(doc, object, edit, stage != nullptr, protectedSelection,
            [this](Box swatch, std::string_view color) {
                palette_.openPalette(ui_, swatch, color, [this](std::string value) -> Status {
                    auto result = InspectorEdit::apply(objectDoc(), InspectorField::color(), value);
                    if (!result) return fail(result.error());
                    return {};
                });
            }, [&](ComponentSection section) { componentList(section, object); });
        if (command != HierarchyAction::None) hierarchyAction(command);
    }

    void componentList(ComponentSection section, GameObject* object) {
        auto& doc = objectDoc();
        components_.draw(ui_, doc, section, object, inspector_.activeKey, inspector_.draft,
                         [&](int y, const auto& label, const auto& value, const auto& key) {
                             if constexpr (std::same_as<std::remove_cvref_t<decltype(key)>, InspectorField>)
                                 inspector_.textField(y, key, value);
                             else inspector_.field(y, label, value, key);
                         }, [&](int y, const auto& label, double value, const auto& type, const ComponentNumber* info) {
                             InspectorNumber number;
                             if (info) number = {info->integral ? .25 : .01, info->minimum, info->maximum, info->integral};
                             if (type == "Primitive3D" && (label == "width" || label == "height" || label == "depth")) {
                                 auto& scene = doc.edit.scene();
                                 number = {scene.display(1), scene.display(1), scene.display(10000)};
                                 value = scene.display(int(value));
                             }
                             inspector_.numberBox(doc, inspector_.fieldBox(y, label), value, InspectorField::component(type, label), number);
                         }, [&](Box box, std::string_view type, std::string_view key) {
                             return !play_.playing() && ExtensionPanel::inspect(doc, ui_, box, type, key,
                                 [&](auto& call) { applyExtension(call); });
                         }, !play_.playing() && !origin() ? megaDrive_.get() : nullptr);
        // Use the full panel for browsing even if Add was clicked below the transform.
        if (components_.browsing()) componentView_ = true;
        if (!components_.keepRequested.empty()) {
            auto type = std::exchange(components_.keepRequested, {});
            if (object && play_.playing() && commit())
                report(inspector_.playEdits.captureFields(doc, object, type), "Captured " + type + " for review on Stop");
        }
        if (!components_.previewRequested.empty()) {
            auto type = std::exchange(components_.previewRequested, {});
            auto& owner = *doc.edit.object();
            for (const auto& c : owner.components)
                if (c.type == type)
                    inspectUI({owner.id, type, Editor::project.root / "src/ui" / type.substr(3), c.material});
        }
        if (!components_.attachmentError.empty()) report(fail(std::exchange(components_.attachmentError, {})), {});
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
    // Keep live controls on the viewport itself. Projects can supply an
    // entirely custom top bar and the viewport can move between docks.
    int playControls(Box region) {
        const int reserved = showingPlay() ? 88 : 266;
        if (region.w < reserved + 106) return region.w;
        const int x = region.x + region.w - 100, y = region.y + 4;
        const unsigned index = play_.speedIndex();
        if (ui_.button({x, y, 22, 22}, "-", false, index > 0)) play_.setSpeed(index - 1);
        if (ui_.button({x + 23, y, 50, 22}, play_.speedLabels[index], play_.speed() != 1.f))
            play_.setSpeed(Alpha::Engine::Authoring::PlayRate{}.index());
        if (ui_.button({x + 74, y, 22, 22}, "+", false, index + 1 < play_.speeds.size()))
            play_.setSpeed(index + 1);
        if (region.w < reserved + 222) return region.w - 106;
        const bool enabled = !playLocked();
        if (ui_.button({x - 116, y, 54, 22}, "Undo", false, enabled && inspector_.playEdits.canUndo()))
            dispatch(Cmd::Undo);
        if (ui_.button({x - 60, y, 54, 22}, "Redo", false, enabled && inspector_.playEdits.canRedo()))
            dispatch(Cmd::Redo);
        return region.w - 222;
    }

    Status viewport() { return viewport(nativeView(), true); }
    Status viewport(Box region, bool header, bool refresh = false, float dt = 1.f / 60) {
        if (auto& session = debug_.code.session; session.embedded())
            return debug_.code.game.draw(session.stream(),session.paused(),debug_.code.launch.backend,ui_,runtime_.draw(),region);
        if (!play_.playing() && stages_.field()) {
            objects().view.fit({region.x, region.y + 31, region.w, region.h - 31}, viewedScene(), false);
            StageViewport frame{runtime_, ui_, region, objects().view.area, styled_};
            auto material=[this](std::string_view path){ return previewSurface(path); };
            auto contexts = std::tuple{SplineEditor::Viewport{objects().view,objects().document,tiles_,material},
                                       StyleEditor::Viewport{}, MaterialEditor::Viewport{tiles_, shaders_, build_.running()},
                                       WidgetEditor::Viewport{dialogue_, dt, !previewFailed_ && !build_.running()}};
            Status result;
            stages_.visitPanel([&]<class T>(T& editor) {
                result = editor.draw(frame, std::get<typename T::Viewport>(contexts));
            });
            if (frame.close) stages_.dismiss([&] { objects().preview.clearSelection(); });
            if (!result) report(std::move(result), {});
            return {};
        }
        auto* stage = origin();
        if (stage) header = true;
        auto& tools = objects();
        auto& doc = tools.document;
        auto& viewport = tools.view;
        auto& preview = tools.preview;
        int a = region.x, w = region.w, top = region.y + (header ? 31 : 0),
            bottom = region.y + region.h;
        const auto& level = doc.edit.scene();
        const bool spatial = level.spatial();
        const int cw = level.canvasWidth, ch = level.canvasHeight;
        if (!play_.playing() && asset_.active()) {
            viewport.area = region;
            viewport.scale = 1;
            styled_ = true;
            if (auto result = asset_.draw(runtime_,ui_,region,tiles_); !result) {
                report(fail(result.error()), {});
                asset_.close();
            }
            return {};
        }
        if (!play_.playing() && DialogueGraph::editing(script_)) {
            viewport.area = {a, top, w, bottom - top};
            viewport.scale = 1;
            graph_.draw(script_, ui_, region);
            return {};
        }
        if (header && w >= 40) {
            ui_.fill({a, region.y, w, 31}, Palette::background);
            const bool previewAsset = !stage && !play_.playing() && script_.active;
            const bool style = previewAsset && StyleAssets::accepts(script_.document().path, Editor::project.root / "assets");
            const bool widget = previewAsset && !style && WidgetStage::supports(script_.document().path);
            const auto bar = viewport.toolbar(region, spatial, true);
            const int left = bar.title;
            if (stage) {
                if (ui_.button({a + 4, region.y + 4, 80, 22}, "Scene")) {
                    closeStages();
                    return {};
                }
            } else if (style) {
                if (ui_.button({a + 4, region.y + 4, 80, 22}, "Edit style")) {
                    pendingPreview_ = script_.document().path;
                    return {};
                }
            } else if (widget) {
                if (ui_.button({a + 4, region.y + 4, 80, 22}, "View UI")) {
                    inspectUI({0, {}, script_.document().path, {}});
                    return {};
                }
            } else {
                tabs_.draw(ui_, region, play_.playing() || !build_.running(), [&](auto tab) { chooseView(tab); });
            }
            if (!play_.playing() && left >= 185) {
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
            } else if (play_.playing()) {
                const int room = playControls(region);
                const bool reload = !menu_.visible() && room >= (showingPlay() ? 235 : 542);
                if (reload && ui_.button({a + 88, region.y + 4, 142, 23},
                        build_.running() ? "Building..." : "Reload C++   Ctrl+B", false,
                        !build_.running() && !catalog_->reloadKey.empty())) dispatch(Cmd::Build);
                const int offset = reload ? 234 : 88;
                if (!showingPlay()) {
                    const int controls = offset + (room >= offset + 178 ? 178 : 0);
                    auto& tool = viewport.transform;
                    const bool scale = viewport.spatialNavigation();
                    if (tool.mode() == TransformTool::Mode::Collider || (!scale && tool.mode() == TransformTool::Mode::Scale))
                        tool.setMode(TransformTool::Mode::Move);
                    if (controls != offset) tool.controls(ui_, a + offset, region.y + 4, scale);
                    if (room >= controls + 60 && ui_.button({a + controls, region.y + 4, 58, 22},
                                                        spatial ? "Camera" : "Fit")) viewport.navigation.reset = true;
                    if (room >= controls + 120 && ui_.button({a + controls + 60, region.y + 4, 58, 22},
                                                        "Focus", false, doc.edit.object())) viewport.navigation.focus = true;
                    if (room >= controls + 172 && ui_.button({a + controls + 120, region.y + 4, 50, 22}, "Snap", viewport.snap))
                        viewport.snap = !viewport.snap;
                    if (room >= controls + 224) ui_.text({a + controls + 180, region.y, 44, 31}, "Live", Palette::heading);
                } else {
                    if (room >= offset + 130)
                        ui_.text({a + offset, region.y, 130, 31}, script_.active ? "Editing / paused" : build_.running() ? "Building..." :
                                 std::to_string(cw) + " x " + std::to_string(ch), dim);
                    if (room >= offset + 290)
                        ui_.text({a + offset + 132, region.y, 158, 31}, "Alt + click to inspect", dim);
                }
            }
            if (!spatial && !play_.playing() && left >= 285 && !dialogue_.source().empty() &&
                ui_.button({a + 193, region.y + 4, 85, 22}, "Dialogue", dialogue_.editing(script_))) {
                if (dialogue_.editing(script_))
                    script_.hide();
                else
                    openSource(dialogue_.source());
            }
            if (!play_.playing())
                viewport.controls(bar, [&](Box box) { return dialogue_.toolbar(script_, ui_, box); });
        }
        const Box content{a, top, w, bottom - top};
        auto view = viewport.fit(content, level, showingPlay() || spatial);
        if (showingPlay()) {
            const auto area = ui_.pixels(viewport.area);
            play_.view({area.x, area.y, unsigned(area.w), unsigned(area.h)});
            if (ui_.gestures.alt && ui_.click(viewport.area)) {
                liveScene_.sync(doc, runtime_, play_, viewport);
                auto picked = liveScene_.pick(runtime_, view, viewport.scale, ui_.mouse.x, ui_.mouse.y,
                                              [&](const Object& o) { return spriteFor(o); });
                if (!picked) report(fail(picked.error()), {});
                else select(*picked);
                ui_.mouse.pressed = false;
            }
            debug_.geometry.begin(runtime_,area,debug_.ecs.selected());
            return {};
        }
        const auto live = play_.playing() ? liveScene_.sync(doc, runtime_, play_, viewport) : SceneController::Projection{};
        const auto& displayed = live.scene ? live.scene->edit.scene() : level;
        auto& context = viewport.navigation.context;
        if (play_.playing() || dialogue_.editing(script_) || stages_.blocked()) context = false;
        if (previewEnabled_ && !dialogue_.editing(script_)) {
            const int page = stage ? -1 : doc.edit.page;
            if (refresh || (!testing_ && preview.stale(doc.revision(), page)))
                preview.refresh(level, script_.sources(), viewport.area, doc.revision(), page);
            if (!play_.playing() && !viewport.navigation.moving() && (ui_.click(viewport.area) || (context && ui_.hover(viewport.area))) &&
                !viewport.transform.dragging() && !viewport.canvasView.dragging() &&
                preview.pick(viewport.area, int(ui_.mouse.x), int(ui_.mouse.y), [&](const auto& source) {
                    select(source.owner ? doc.edit.scene().indexOf(source.owner) : -1);
                    componentView_ = true;
                    if (auto* owner = doc.edit.object()) components_.reveal(*owner, source.type);
                })) {
                ui_.mouse.pressed = false;
                if (context) {
                    hierarchyMenu_.openWidget(int(ui_.mouse.x), int(ui_.mouse.y), doc);
                    context = false;
                } else if (ui_.gestures.twice) inspectUI(preview.source(*preview.selected()), preview.ordinal());
            }
        }
        auto selectObject = [&](int index, bool toggle) {
            select(live.scene ? liveScene_.source(index) : index, toggle);
            if (live.scene) liveScene_.selection(doc.edit);
            if (context) hierarchyMenu_.openView(int(ui_.mouse.x), int(ui_.mouse.y), tools.edits, viewport.grid, viewport.snap);
        };
        auto group = [&](std::vector<int> indices, int active, int anchor) {
            if (live.scene) {
                for (auto& i : indices) i = liveScene_.source(i);
                active = liveScene_.source(active);
                anchor = liveScene_.source(anchor);
            }
            selectGroup(std::move(indices), active, anchor);
            if (live.scene) liveScene_.selection(doc.edit);
        };
        auto finish = [&](Status status) {
            if (!live.scene) return status;
            if (!status) liveScene_.cancel(viewport);
            else if (auto edited = liveScene_.finish(doc, runtime_, play_, viewport, ui_.mouse,
                     [&](auto* instance, const auto* start) {
                         return inspector_.playEdits.capturePose(doc, instance, start);
                     }); !edited) report(std::move(edited), {});
            return status;
        };
        auto material = [&](const auto& path) { return previewSurface(path); };
        auto debugGeometry = [&] {
            auto* item = doc.edit.object();
            if (auto* draw = debug_.geometry.begin(runtime_,spatial ? viewport.area : content,item ? item->id : 0))
                DebugGeometry::scene(*draw,runtime_,viewport,displayed,[&](const Object& object) { return spriteFor(object); });
        };
        if (spatial) {
            auto status = finish(viewport.drawWorld(runtime_, view, tiles_, selectObject, group, material, styled_,
                                             [&](const Object& object) { return spriteFor(object); }, live));
            if (!status && !testing_) {
                if (message_ != status.error()) report(std::move(status), {});
                return {};
            }
            if (status && debug_.geometry.enabled()) debugGeometry();
            return status;
        }
        auto status = finish(viewport.drawCanvas(runtime_.draw(), content, dialogue_.editing(script_), styled_, selectObject,
                                           group, [&](const Object& object) { return spriteFor(object); }, material, live));
        if (status && debug_.geometry.enabled() && !dialogue_.editing(script_)) debugGeometry();
        if (dialogue_.editing(script_)) {
            dialogue_.draw(script_, ui_, runtime_, viewport.area);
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
    int statusReserve() {
        return ThemePicker::width + (ExtensionPanel::available(objectDoc()) ? ExtensionPanel::width : 0);
    }
    void statusBar(bool overScene) {
        WorkspaceChrome::Status status{script_.pending(), document_.dirty, play_.playing(), DialogueGraph::editing(script_),
                                       viewedScene(), objects().view.transform.mode()};
        const auto drafts = Editor::project.files().draftCount();
        const int space = drafts && ui_.width > statusReserve() + 300 ? 144 : 0;
        const int reserve = statusReserve() + space;
        WorkspaceChrome::statusBar(ui_, status, objects().view.navigation, overScene, dim, reserve);
        if (space && ui_.button({ui_.width - reserve, ui_.height - 22, space-4, 22},
                                "Local drafts " + std::to_string(drafts), true, !assetsBusy()))
            openStudio("VersionStudio", {}, {Vcs::FileAction::Drafts, {}});
        if (ExtensionPanel::available(objectDoc()))
            extensions_.button(objectDoc(), ui_, ui_.width - ThemePicker::width, !play_.playing());
        themes_.button(ui_, !play_.playing());
    }

    void prepare(EditorFrame& frame) {
        frame.documentLocked = !editableScene();
        auto& view = objects().view;
        frame.flags = {view.grid, view.snap, build_.running(), error_, false, previewEnabled_};
        frame.message = message_;
        auto& scene = viewedScene();
        if (scene.spatial()) {
            auto& camera = view.world.camera();
            auto eye = camera.eye(scene.objects[scene.camera()]);
            frame.camera = {eye.position.x,
                            eye.position.y,
                            eye.position.z,
                            eye.rotation.x,
                            eye.rotation.y,
                            eye.rotation.z,
                            1,
                            camera.distance()};
        } else {
            const auto& canvas = view.canvasView.canvas;
            frame.camera = {canvas.x, canvas.y, 0, 0, 0, 0, canvas.zoom};
        }
        frame.focus = inspector_.activeKey == "LuaField" ? customFocus_ : "";
        if (!frame.focus.empty())
            frame.draft = inspector_.draft;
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
            inspector_.activeKey = "LuaField";
            customFocus_ = frame.focus;
            inspector_.draft = frame.draft;
        }
        if (frame.placeCamera) {
            auto& c = frame.camera;
            if (document_.edit.scene().spatial())
                objects().view.world.camera().place({{c.x, c.y, c.z}, {c.rx, c.ry, c.rz}},
                                          std::clamp(c.distance, .15f, 3500.f));
            else
                objects().view.canvasView.canvas = {c.x, c.y, std::clamp(c.zoom, .25f, 32.f),
                           document_.edit.scene().canvasWidth, document_.edit.scene().canvasHeight};
        }
        objects().view.grid = frame.flags.grid;
        objects().view.snap = frame.flags.snap;
        previewEnabled_ = frame.flags.preview;
        for (const auto& [kind, arg] : frame.requests) {
            if (kind == "sceneHistory" && !play_.playing() && editableScene()) {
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
    bool dropdownOpen() {
        return files_.filtering() || dock_.filtering() || objects().view.choosingStep() ||
               debug_.choosing() || inspector_.choosingUnit();
    }
    WorkspaceFocus focus() {
        auto* field = stageField();
        return {.builds = builds_.active(), .history = history_.open, .finder = finder_.active(),
                .files = files_.capturing(), .theme = themes_.active(), .extensions = extensions_.active(),
                .menu = menu_.active(), .context = contextOpen(), .dropdown = dropdownOpen(),
                .field = components_.choicesOpen() || (field && field->choosing()),
                .scrubbing = inspector_.numberDrag.active()};
    }
    bool editShortcutAvailable() const {
        return !files_.capturing() && !history_.open && !finder_.active() && !play_.playing();
    }
    void drawDropdowns(Window* window, bool open, const WorkspacePointer& pointer) {
        if (!dropdownOpen()) return;
        pointer.restore(ui_, open);
        auto* input = open ? window : nullptr;
        files_.drawFilters(ui_, input);
        dock_.drawFilters(input);
        objects().view.drawSteps(input);
        debug_.drawMenus(ui_,input);
        inspector_.drawUnits(objectDoc(),input);
    }
    void reloadChanges(float dt) {
        if (testing_ || studio_.writing()) return;
        live_.poll(Editor::project.root, Editor::project.build);
        if (build_.running() || finder_.writing() || componentFiles_.busy() || conversion_.running()) return;
        auto& changes = live_.pending();
        if (changes.requiresModuleBuild()) moduleOutdated_ = true;
        if (!changes.sources.empty()) {
            for (const auto& path : changes.sources) {
                if (!play_.playing()) continue;
                auto result = LiveSources::apply(Editor::project.root, path, play_, runtime_, std::clamp(dt, 0.f, .1f));
                if (!result) report(fail("Kept previous version of " + path + ". " + result.error()), {});
                else if (*result) report({}, "Reloaded " + path + " (" + std::to_string(*result) + ")");
                else report({}, "No active instances of " + path);
            }
            changes.sources.clear();
        }
        if (!changes.assets.empty()) shaders_.invalidateAssets(changes.assets);
        if (shaders_.poll(Editor::project.root / "assets")) {
            if (auto s=build_.reloadAssets(); !s) report(std::move(s), {});
            return;
        }
        if (!changes.code || debug_.code.session.active() || script_.pending() || document_.dirty ||
            inspector_.editingField() || inspector_.numberDrag.active() || components_.choicesOpen()) return;
        changes.code = false;
        if (play_.playing() && catalog_->reloadKey.empty()) {
            changes.imports = false;
            moduleOutdated_ = true;
            report(fail("Module inputs changed. Stop Play and build the module to apply them."), {});
            return;
        }
        const bool imports = std::exchange(changes.imports, false);
        report(build_.start(), imports ? "Importing changed assets and rebuilding module" :
                                         "C++ sources changed. Building module");
    }
    // Collect saves and checkout requests after the last host has drawn and
    // before inactive tabs can be removed by the next frame.
    void studioUpdates() {
        checkOut(studio_.takeCheckout());
        auto changes = studio_.changes();
        if (!changes.empty()) {
            files_.assetsChanged();
            stages_.closeFiles([&](const auto& file) { return changes.contains(file); });
            if (asset_.active() && changes.contains(asset_.path)) asset_.close();
            stages_.refreshAssets();
            script_.refreshSymbols();
            for (const auto& path : changes) {
                const auto key = path.lexically_relative(Editor::project.root).generic_u8string();
                if (key == u8"game.megadrive.json") megaDrive_ = MegaDriveInspector::open(Editor::project);
                if (key.starts_with(u8"src/") || key.starts_with(u8"include/") || key.starts_with(u8"assets/") ||
                    key.starts_with(u8"cmake/") || key.ends_with(u8".cmake") || key == u8"CMakeLists.txt")
                    moduleOutdated_ = true;
                if ((key.ends_with(u8".ecs.json") || key.ends_with(u8"System.hpp") || key.ends_with(u8".graph.hpp")) &&
                    !Editor::project.files().drafted(path))
                    live_.saved(Editor::project.root, path);
                if (!graphMaterial_.empty() && path.extension()==".mat") graphMaterial_=path;
                if (auto s = script_.fileRemoved(path); !s) report(std::move(s), {});
            }
            if (!document_.dirty && std::ranges::any_of(changes, [&](const auto& file) { return document_.usesFile(file); })) {
                closeStages();
                if (auto status = document_.load(true); !status) report(std::move(status), {});
                else {
                    restoreHistory();
                    select(-1);
                }
            }
        }
        if (!studio_.has("ShaderStudio") && !graphMaterial_.empty()) browse(std::exchange(graphMaterial_,{}));
    }
    Status drawFrame(Window* window, float dt = 1.f / 60) {
        const auto& edit = document_.edit;
        auto profileFrame = dock_.profile(runtime_, unsigned(edit.page) < edit.data.scenes.size()
            ? std::string_view(edit.data.scenes[edit.page].name) : std::string_view{}, document_.dirty);
        checkout_.poll([&](Status result, const auto& info) { report(std::move(result), info); });
        accessHint_.reset();
        if (auto notice = Editor::project.files().takeNotice(); !notice.empty())
            output_.post(Output::Console, notice);
        const bool modalWindow = focus().captured() || inspector_.playEdits.pending();
        auto* mainWindow = window;
        docks_.begin(ui_, window, modalWindow || studio_.writing());
        if (auto s = studio_.begin(ui_, runtime_, dt, !studio_.active() && (modalWindow || assetsBusy()), [&] {
                if (!commit()) return false;
                if (auto* field = stageField(); field && !field->finish()) return false;
                syncStages();
                return true;
            }, &docks_.drag()); !s) report(std::move(s), {});
        if (auto s = dock_.drawFloating(runtime_, dt, modalWindow || build_.running() || studio_.writing()); !s)
            report(std::move(s), {});
        // Commands target the workspace even when issued from a detached console.
        if (studio_.active()) {
            if (auto command = dock_.takeCommand(); !command.empty()) {
                studio_.workspace();
                execute(std::move(command), window);
            }
        }
        // Show the actual workspace under a dragged full-screen tab.
        const bool toolFrame = studio_.active() && !docks_.dragging();
        // A detached or docked tool can start a write after docks_.begin().
        // Keep drawing the workspace without accepting edits during replacement.
        if (!toolFrame && studio_.writing()) {
            window = nullptr;
            WorkspacePointer::block(ui_);
        }
        if (!toolFrame) docks_.route(ui_, window);
        else if (docks_.cancelled()) {
            window = nullptr;
            WorkspacePointer::block(ui_);
        }
        if (toolFrame) {
            output_.flush();
            studio_.draw(ui_, input_.take(window), window, dt, runtime_.draw(), &runtime_);
        }
        if (toolFrame) {
            studioUpdates();
            if (auto s = docks_.finish(ui_, runtime_); !s) report(std::move(s), {});
            if (mainWindow && !testing_)
                if (auto saved = docks_.save(); !saved) report(std::move(saved), {});
            if (auto s = input_.listen(studio_.typing(), mainWindow); !s) return s;
            if (auto s = ui_.finish(); !s) return s;
            return tickCovered();
        }
        debug_.beginFrame();
        inspector_.beginFrame();
        debug_.geometry.clear();
        auto source = [&](const auto& file, int line) {
            if (play_.playing()) return;
            openSource(file,unsigned(line));
        };
        debug_.code.session.poll([&](const auto& file, int line) {
            action("CodeDebugger");
            source(file,line);
        }, [&](auto text) { output_.post(Output::Game,text); });
        const bool blocked = debug_.code.session.embedded() && focus().captured();
        if (debug_.code.game.input(debug_.code.session,window,ui_,blocked)) {
            if (debug_.code.game.focused()) {
                debug_.code.keys(*window,[&] { startDebug(); },[&] { toggleBreakpoint(); });
                WorkspacePointer::block(ui_);
            }
            window = nullptr;
        }
        auto profileEditor = Alpha::Engine::FrameProfiler::zone(runtime_, "Editor", "Workspace");
        if (!finder_.active()) finder_.collectCompleted();
        if (componentFiles_.busy() && !build_.ready()) {
            input_.take(window);
            output_.flush();
            const WorkspacePointer pointer{ui_.mouse, ui_.gestures};
            const bool open = dropdownOpen();
            if (open) {
                WorkspacePointer::block(ui_);
            }
            files_.beginFrame();
            objects().view.beginToolbar();
            dock_.output().begin(true);
            ui_.fill({0, 0, ui_.width, ui_.height}, Palette::panel);
            ui_.text({16, 12, ui_.width - 32, 26}, componentFiles_.recovering() ?
                     "Restoring the previous game module" : "Checking component changes   /   Building game module");
            (void)dock_.output().draw(ui_, {0, 50, ui_.width, ui_.height - 50}, true, nullptr);
            drawDropdowns(window, open, pointer);
            if (auto result = ui_.finish(); !result) return result;
            return tickCovered();
        }
        if (projectTests_.active()) {
            input_.take(window);
            projectTests_.draw(ui_, window);
            if (auto status = input_.listen(false, window); !status) return status;
            if (auto status = ui_.finish(); !status) return status;
            return tickCovered();
        }
        if (builds_.platforms()) {
            if (auto result = builds_.drawPlatforms(ui_, input_.take(window), window))
                platformsClosed(std::move(*result));
            if (auto status = input_.listen(builds_.typing(), window); !status) return status;
            if (auto status = ui_.finish(); !status) return status;
            return tickCovered();
        }
        // Keep drawing the workspace while the confirmation owns input. Only
        // a dialog present at frame start can receive this frame's events.
        const bool confirming = builds_.confirming();
        WorkspacePointer dialog{};
        if (confirming) {
            input_.take(window);
            window = nullptr;
            dialog = WorkspacePointer::take(ui_);
        }
        if (ui_.mouse.pressed && ui_.mouse.y > 38) componentFocus_ = false;
        const int page = document_.edit.page;
        const bool wasPlaying = play_.playing();
        const bool wasShowingPlay = showingPlay();
        const bool editingPlaySource = wasPlaying && script_.active;
        if (asset_.slicing()) asset_.sprites.advance(dt);
        if (!asset_.warning.empty()) report(fail(std::exchange(asset_.warning,{})),{});
        if (conversion_.ready()) {
            files_.assetsChanged();
            report(conversion_.finish(), "UI converted");
        }
        if (!finder_.writing() && build_.ready()) {
            inspector_.numberDrag.cancel(objectDoc());
            finishBuild();
        }
        if (!testing_ && play_.playing() && !build_.running() && inspector_.activeKey.empty() &&
            !components_.choicesOpen() && !inspector_.numberDrag.active() && modules_.replacementReady())
            replaceCode();
        reloadChanges(dt);
        const bool pointerPress = ui_.mouse.pressed || (ui_.gestures.pressed & RightButton);
        if (inspector_.editingField() && pointerPress && !commit()) {
            WorkspacePointer::block(ui_);
        }
        auto owner = focus();
        const bool menuOpen = owner.menu;
        const bool pickingList = owner.dropdown;
        const bool contextMenu = owner.context;
        const bool choosing = owner.choosing();
        const bool scrubbing = owner.scrubbing;
        if (auto* field = stageField(); field && field->active()) field->modifiers(window);
        components_.beginChoices(objects().edits.hiddenId);
        inspector_.numberHover = false;
        const bool fileMenu = owner.files;
        if (auto* f = stageField(); f && f->active() && !choosing && !owner.theme && !owner.extensions &&
            pointerPress && !f->inside(ui_.mouse)) {
            if (!f->finish()) {
                ui_.mouse.pressed = false;
                ui_.gestures.pressed = 0;
            }
            syncStages();
        }
        const bool reviewing = !play_.playing() && inspector_.playEdits.pending();
        if (ui_.mouse.pressed || choosing || reviewing) debug_.blur();
        auto* shortcuts = reviewing || debug_.typing() || dock_.terminalFocused() || choosing || scrubbing || finder_.writing() || files_.naming()
            ? nullptr : window;
        if (shortcuts && editShortcutAvailable() &&
            !themes_.active() && window->isKeyPressed(Alpha::Engine::Key::F1))
            extensions_.open(objectDoc());
        owner.extensions = extensions_.active();
        if (owner.extensions) shortcuts = nullptr;
        if (shortcuts && editShortcutAvailable() &&
            window->isKeyPressed(Alpha::Engine::Key::F4) && !ui_.gestures.alt)
            themes_.open();
        owner.theme = themes_.active();
        if (owner.theme) shortcuts = nullptr;
        if (shortcuts && editShortcutAvailable() && componentHistoryFocused()) {
            using Alpha::Engine::Key;
            const bool ctrl = window->isKeyDown(Key::LeftCtrl) || window->isKeyDown(Key::RightCtrl);
            const bool shift = window->isKeyDown(Key::LeftShift) || window->isKeyDown(Key::RightShift);
            auto command = ctrl ? EditorKeys::pressedHistory([&](Key k) { return window->isKeyPressed(k); }, shift) : Cmd::None;
            if (command != Cmd::None && componentFiles_.available(command == Cmd::Redo)) {
                componentUndo(command == Cmd::Redo);
                input_.take(window);
                return ui_.finish();
            }
        }
        if (shortcuts && !play_.playing() && !finder_.active() && window->isKeyPressed(Alpha::Engine::Key::Escape)) {
            if (origin() && (components_.materials.active() || creator_.active || components_.adding()) &&
                !history_.open && !fileMenu) {
                creator_.active = false;
                resetInspector();
                shortcuts = nullptr;
            } else if (inspecting() && !history_.open && !fileMenu && inspector_.activeKey.empty()) {
                if (origin()) closeStages();
                else stages_.escape([&] { resetInspector(); scene_.preview.clearSelection(); });
                shortcuts = nullptr;
            }
            objects().tree.cancel();
            components_.cancelReferenceDrag();
            components_.materials.close();
            files_.cancel();
        }
        if (shortcuts && window->isKeyPressed(Alpha::Engine::Key::F6)) openPlatforms();
        if (shortcuts && window->isKeyPressed(Alpha::Engine::Key::F7))
            example();
        if (shortcuts && !finder_.active() && window->isKeyPressed(Alpha::Engine::Key::F8))
            history_.toggle(script_.active);
        const bool historyAtFrameStart = history_.open;
        if (history_.open && window && window->isKeyPressed(Alpha::Engine::Key::Escape))
            history_.open = false;
        const WorkspacePointer pointer{ui_.mouse, ui_.gestures};
        if (shortcuts && !history_.open && !play_.playing() && (window->isKeyDown(Alpha::Engine::Key::LeftCtrl) || window->isKeyDown(Alpha::Engine::Key::RightCtrl))) {
            if (window->isKeyPressed(Alpha::Engine::Key::O)) dispatch(Cmd::FindFile);
            if (window->isKeyDown(Alpha::Engine::Key::LeftShift) || window->isKeyDown(Alpha::Engine::Key::RightShift)) {
                if (window->isKeyPressed(Alpha::Engine::Key::F)) dispatch(Cmd::FindText);
                if (window->isKeyPressed(Alpha::Engine::Key::H)) dispatch(Cmd::ReplaceText);
            }
        }
        owner.history = history_.open;
        owner.finder = finder_.active();
        const bool finding = owner.finder;
        const bool modal = owner.modal(confirming, reviewing);
        if (scrubbing) {
            if (!window || modal || play_.playing() || window->isKeyPressed(Alpha::Engine::Key::Escape)) {
                inspector_.numberDrag.cancel(objectDoc());
            } else {
                auto result = inspector_.numberDrag.update(objectDoc(), pointer.mouse, InspectorMotion::speed(window),
                                                [&](const auto& key, const auto& value) { inspector_.focusField(key, value); });
                if (!result) report(fail(result.error()), {});
                else if (*result) report({}, "Modified");
            }
        }
        if (modal || choosing || scrubbing) {
            WorkspacePointer::block(ui_);
        }
        if (shortcuts && editShortcutAvailable() &&
            debug_.code.keys(*shortcuts,[&] { startDebug(); },[&] { toggleBreakpoint(); })) shortcuts = nullptr;
        if (shortcuts && window->isKeyPressed(Alpha::Engine::Key::F10)) {
            style_.toggleSafe(ui_, panels_);
            objects().view.mouse.cancel();
            inspector_.cancel();
            report({}, style_.safe() ? "Default layout   /   F10 to resume Lua" : "Lua layout enabled");
        }
        if (shortcuts && !play_.playing() && window->isKeyPressed(Alpha::Engine::Key::F9)) {
            if (!style_.safe())
                style_.toggleSafe(ui_, panels_);
            openStyle();
        }
        auto* editorInput = owner.blocksEditor(reviewing) ? nullptr : window;
        auto events = input_.take(editorInput);
        const bool terminalShortcut = window && !modal && !choosing && !scrubbing && window->isKeyPressed(Alpha::Engine::Key::Grave) &&
            (window->isKeyDown(Alpha::Engine::Key::LeftCtrl) || window->isKeyDown(Alpha::Engine::Key::RightCtrl));
        dock_.begin(modal, terminalShortcut);
        bool typing = fileMenu || choosing || scrubbing || terminalShortcut || dock_.focused() || debug_.typing() || historyAtFrameStart;
        if (files_.naming() && !modal) {
            typing = true;
            files_.input(events, window, [&](Status status) { report(std::move(status), "File operation complete"); });
        } else if (!components_.referenceOpen()) {
            if (debug_.typing()) debug_.events(events,window);
            else dock_.events(events, window, terminalShortcut);
        }
        if (!reviewing && !finder_.writing()) {
            if (auto command = dock_.takeCommand(); !command.empty())
                execute(std::move(command), window);
        }
        output_.flush();
        bool customInput = inspector_.activeKey == "LuaField";
        if (customInput && window && !modal && !typing)
            keyboard(*window);
        auto now = std::chrono::steady_clock::now();
        bool refresh = now >= refreshAt_ && !testing_;
        EditorFrame frame(document_, components_, script_, ui_, play_, runtime_, editorInput);
        frame.terminalToggle = terminalShortcut;
        dock_.prepare(frame);
        frame.documentLocked = reviewing || inspecting() || choosing || scrubbing || finder_.writing() || !editableScene();
        if (refresh) {
            refreshAt_ = now + std::chrono::milliseconds(180);
            if (!style_.safe())
                style_.refresh(script_.sources(), frame, modules_);
        }
        bool custom = style_.enabled() && layout(frame, dt);
        const bool terminalDock = custom && frame.drawing.terminalDock;
        if (terminalShortcut && !terminalDock)
            dock_.toggleTerminal();
        if (!custom)
            panels_.update(ui_, script_.active, script_.wide, window != nullptr);
        const auto original = custom ? frame.pane("Scene") : nativeView();
        const int footer = custom && frame.pane("StatusBar").h ? frame.pane("StatusBar").y : ui_.height-23;
        const int split = custom ? original.y + original.h + 2 : panels_.bottom + 2;
        auto bottomArea = custom ? frame.pane("DockArea") : Box{};
        if (!bottomArea.w)
            bottomArea = {original.x, split, original.w, std::max(0, footer - split)};
        docks_.layout(custom ? frame.pane("Hierarchy") : Box{0,40,panels_.left,panels_.bottom-40},
                      custom ? frame.pane("Project") : Box{0,split,panels_.left,footer-split},
                      original, custom ? frame.pane("Inspector") : Box{panels_.right,40,ui_.width-panels_.right,footer-40},
                      bottomArea);
        if (play_.playing() || debug_.code.session.embedded()) docks_.show(DockSite::Scene);
        auto scene = docks_.native(DockSite::Scene);
        const bool embedded = debug_.code.session.embedded();
        bool header = embedded || play_.playing() || origin() || !custom || frame.drawing.sceneHeader ||
                      (script_.active && WidgetStage::supports(script_.document().path));
        int head = header ? 31 : 0;
        bool visible = scene.w >= 40 && scene.h >= head + 30;
        if (embedded || modal || showingPlay() || !stages_.sceneNavigation() || asset_.active() || DialogueGraph::editing(script_) || !visible || (custom ? frame.flags.dragging : panels_.resizing()) ||
            objects().dragging()) {
            objects().view.mouse.cancel();
            objects().view.navigation = {};
        } else {
            Box area{scene.x + 2, scene.y + head, scene.w - 4, scene.h - head - 4};
            objects().view.navigation = objects().view.mouse.read(ui_, area, objects().view.spatialNavigation(), window, dt);
        }
        const bool graphActive = !embedded && visible && !play_.playing() && DialogueGraph::editing(script_);
        if (!graphActive) graph_.closeMenu();
        if (!graphActive || ui_.mouse.pressed || typing || modal || customInput) graph_.blur();
        if (!typing && !modal && !objects().view.navigation.moving() && !customInput && inspector_.activeKey != "LuaField") {
            if (script_.active) {
                for (const auto& event : events) {
                    const auto& key=event.key;
                    if ((key.mod & Alpha::Engine::KeyModifier::Control) && !key.repeat) {
                        if (dispatch(EditorKeys::workspace(key.scancode,
                                                           key.mod & Alpha::Engine::KeyModifier::Shift))) break;
                    }
                    if (!graphActive || !graph_.handle(script_, event)) script_.input(event, window);
                }
            } else if (window && stageField() && shortcuts && Editor::project.files().editable(inspectedPath())) {
                StageInput::handle(*stageField(), events, window, [&](Cmd command) {
                    dispatch(command);
                });
                syncStages();
            } else if (window && shortcuts) {
                keyboard(*window);
                syncStages();
            }
        }
        if (script_.active && ui_.mouse.pressed && !script_.press()) ui_.mouse.pressed = false;
        menu_.beginFrame();
        if (custom) {
            const auto menu = frame.pane("MenuBar");
            menu_.bar(ui_, menu, frame.drawing.spaceAfterMenu(menu, ui_.width));
            auto box = frame.pane("Toolbar");
            ui_.region(box, 0, 0, box.w, box.h, [&] { toolbar(); });
        } else
            toolbar();
        if (!wasPlaying && !play_.playing() && page != document_.edit.page)
            objects().view.reset();
        if (play_.playing() && document_.edit.page != play_.scene()) {
            inspector_.playEdits.clearHistory();
            liveScene_.cancel(objects().view);
            liveScene_.clear();
            document_.edit.page = play_.scene();
            select(-1);
        }
        if (inspecting() && (play_.playing() || (creator_.active && !origin()) || script_.active || page != document_.edit.page))
            closeStages();
        files_.beginFrame();
        if (auto* widget = stages_.get<WidgetEditor>())
            widget->stage.readOnly = !Editor::project.files().editable(widget->path());
        objects().view.beginToolbar();
        const auto h = docks_.native(DockSite::Hierarchy);
        const auto p = docks_.native(DockSite::Project);
        if (!custom && !docks_.grouped(DockSite::Hierarchy)) hierarchy(panels_.left, panels_.bottom);
        else ui_.region(h, 0, 40, h.w, h.h + 63, [&] { hierarchy(h.w, h.h + 40); });
        if (!custom && !docks_.grouped(DockSite::Project)) project(panels_.left, panels_.bottom, window);
        else ui_.region(p, 0, 2, p.w, p.h + 25, [&] { project(p.w, 0, window); });
        styled_ = false;
        if (materialVersion_ != document_.history().head()) {
            materialVersion_ = document_.history().head();
            spriteLibrary_.clear();
            previewFailed_ = false;
            refresh = true;
        }
        objects().view.navigation.focus |= std::exchange(focusRequested_, false);
        const bool editing3D = !embedded && visible && !showingPlay() && !graphActive && !asset_.active() && stages_.sceneNavigation() &&
                               (viewedScene().spatial());
        if (!editing3D) {
            objects().view.world.release();
            if (!stages_.usesTiles() && (!asset_.active() || asset_.image())) tiles_.release();
        }
        if (visible) {
            const bool sceneView = stages_.sceneNavigation();
            objects().view.readOnly = play_.playing() || !editableScene();
            if (auto status = viewport(scene, header,refresh,dt); !status)
                return status;
            if (!embedded && sceneView && !stages_.field() && stages_.sceneNavigation() && !showingPlay() && !asset_.active() && !DialogueGraph::editing(script_) &&
                !dialogue_.editing(script_) && previewEnabled_) {
                auto& tools = objects();
                tools.preview.draw(runtime_.draw(), tools.view.area, [&](const char*) {
                    if (!previewFailed_ && !build_.running()) {
                        styled_ = true;
                        return true;
                    }
                    return false;
                });
                tools.preview.outline(ui_, tools.view.area);
            }
        } else if (embedded) {
            debug_.code.game.hide(debug_.code.session.stream());
        } else {
            objects().view.area = {0, 0, 1, 1};
            objects().view.scale = 1;
            if (showingPlay())
                play_.view({0, 0, 1, 1});
        }
        const auto& rendered = objects().view;
        const auto area = ui_.pixels(rendered.area);
        const float zoom = rendered.scale * (rendered.area.h > 0 ? float(area.h) / rendered.area.h : 1.f);
        Camera2D camera = embedded ? Camera2D{} : Camera2D{-area.x / zoom, -area.y / zoom, zoom};
        themes_.beginFrame();
        auto drawInspector = [&] {
            auto i = docks_.native(DockSite::Inspector);
            if (!custom && !docks_.grouped(DockSite::Inspector)) inspector(window);
            else ui_.region(i, panels_.right, 40, panels_.right + i.w, i.h + 63, [&] { inspector(window); });
        };
        if (custom) {
            WorkspaceChrome::controls(ui_, frame.drawing.items, frame.pane("CodeNavigation"), script_,
                                      !modal && !play_.playing() && !frame.documentLocked, docks_.coveredBottom());
            drawInspector();
            if (docks_.showing(DockSite::Bottom)) {
                dock_.drawPanes(frame, window, modal);
                auto historyBox = frame.pane("History");
                history_.draw(ui_, historyBox, document_, script_, !play_.playing() && editableScene(), [&] { restoreHistory(); });
            }
            auto s = frame.pane("StatusBar");
            const bool overScene = ui_.hover(scene);
            ui_.region(s, 0, 0, s.w, 22, [&] { statusBar(overScene); });
        } else {
            drawInspector();
            if (docks_.showing(DockSite::Bottom))
                dock_.draw(panels_.left + 2, panels_.bottom + 2, panels_.right - panels_.left - 4, window,
                       style_, play_.playing(), script_.active, [&](auto key) { action(key); });
            statusBar(ui_.hover(scene));
            panels_.draw(ui_);
        }
        debug_.draw(ui_,dock_.debugBox(),modal ? nullptr : window,runtime_,play_,catalog_ && catalog_->customDraw,
                    !assetsBusy(),build_.running() && build_.debugging(),[&] { startDebug(); },source,catalog_.get());
        if (auto status = docks_.draw(ui_, runtime_, input_, dt, modal || scrubbing || fileMenu, assetsBusy()); !status)
            report(std::move(status), {});
        if (!reviewing && !finder_.writing()) {
            if (auto command = dock_.takeCommand(); !command.empty()) execute(std::move(command), mainWindow);
        }
        if (auto* field = stageField(); field && field->choosing()) {
            if (modal || play_.playing())
                field->cancel();
            else {
                pointer.restore(ui_, choosing);
                field->choices(ui_, choosing ? window : nullptr);
                if (field == &palette_ && !field->error.empty()) report(fail(std::exchange(field->error, {})), {});
                if (choosing) {
                    WorkspacePointer::block(ui_);
                }
                syncStages();
            }
        }
        if (!modal) {
            const int labelLeft = custom ? frame.pane("Inspector").x : panels_.right;
            inspector_.drawError(labelLeft);
            if (!play_.playing()) {
                if (auto* field = stageField()) field->drawError(ui_, labelLeft);
            }
        }
        if (components_.choicesOpen()) {
            if (modal) components_.closeChoices();
            else {
                pointer.restore(ui_);
                if (!choosing) {
                    ui_.mouse.pressed = false;
                    ui_.gestures.rows = 0;
                }
                components_.drawChoices(ui_, objectDoc(), choosing ? window : nullptr,
                                        [&](InspectorField field, double value) { applyField(std::move(field), value); },
                                        choosing ? std::span<const TextInput::Input>{events} : std::span<const TextInput::Input>{});
                if (choosing) {
                    WorkspacePointer::block(ui_);
                }
            }
        }
        if (!play_.playing() && !modal && !build_.running() && stages_.sceneNavigation() && !stages_.field() && !stages_.blocked()) {
            for (const auto& drop : ui_.gestures.files) {
                const auto file = std::filesystem::path(std::u8string_view(
                    reinterpret_cast<const char8_t*>(drop.path.data()), drop.path.size()));
                if (files_.accepts(drop.x, drop.y))
                    report(files_.importFile(file, drop.x, drop.y), "Copied file into project");
                else
                    dropAsset(file, visible && objects().view.area.contains(drop.x, drop.y), drop.x, drop.y);
            }
            if (const auto& file = files_.released(); !file.empty() && visible && ui_.hover(objects().view.area) &&
                AssetOpening::resolve(Editor::project.root, file, false, false, true).drag)
                dropAsset(file, true, ui_.mouse.x, ui_.mouse.y);
            if (!ui_.mouse.down && !pendingPreview_.empty()) {
                auto path = std::exchange(pendingPreview_, {});
                if (!ui_.hover(objects().view.area)) previewAsset(path);
            }
        }
        syncStages();
        diagnostic(dock_.finish());
        if (auto status = input_.listen(docks_.typing() || debug_.code.game.focused() || (window && ((stageField() && stageField()->active()) ||
                                                   components_.referenceOpen() || dock_.focused() || debug_.typing() ||
                                                   script_.active || finder_.active() || files_.naming())),
                                        mainWindow);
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
        changed(previewError_, objects().preview.error, Output::Error);
        changed(scriptInfo_, script_.info, Output::Info);
        style_.finish(frame);
        if (menuOpen) {
            pointer.restore(ui_);
        }
        const auto command = menu_.draw(ui_, menuOpen ? window : nullptr,
            {play_.playing(), build_.running(), catalog_ && !catalog_->reloadKey.empty(),
             script_.active, ExtensionPanel::available(objectDoc()), live_.enabled(), assetsBusy()});
        if (!command.empty()) action(command);
        if (reviewing) {
            pointer.restore(ui_);
            const int width = std::min(ui_.width - 16, 600), height = std::min(ui_.height - 32, 506);
            const Box box{(ui_.width - width) / 2, (ui_.height - height) / 2, width, height};
            const auto revision = document_.revision();
            auto status = inspector_.playDialog.draw(ui_, box, document_, inspector_.playEdits);
            if (!status || !inspector_.playEdits.pending())
                report(std::move(status), revision == document_.revision() ? "Discarded Play edits" : "Applied Play edits");
        } else if (finding) {
            pointer.restore(ui_);
            finder_.draw(ui_, events, window, [&](const auto& hit, const auto& query, SearchOptions options) {
                browse(hit.path, true, query, hit.offset, options);
            }, [&](auto changes, auto direction) { return prepareProjectChanges(changes, direction); },
               [&](auto changes, auto direction) { finishProjectChanges(changes, direction); },
               [&] { return script_.drafts(); });
        } else if (historyAtFrameStart && history_.open) {
            // A menu command can open History after input routing. Its click belongs to the menu.
            pointer.restore(ui_);
            int w = std::min(ui_.width - 16, 520), h = std::min(ui_.height - 70, 506);
            Box box{(ui_.width - w) / 2, (ui_.height - h) / 2, w, h};
            history_.draw(ui_, box, document_, script_, !play_.playing() && editableScene(), [&] { restoreHistory(); }, true);
            if (ui_.mouse.pressed && !ui_.hover(box))
                history_.open = false;
        }
        if (!style_.error.empty() && !style_.safe()) {
            const int available = ui_.width - statusReserve();
            ui_.fill({0, ui_.height - 22, available, 22}, 0x522523);
            ui_.text({8, ui_.height - 22, available - 16, 22},
                     "F9  Editor UI   F10  Default    " + style_.error, 0xffd1c6);
        }
        files_.drawDrag(ui_, pointer.mouse);
        if (!contextOpen() && !modal) {
            files_.drawAccessHint(ui_);
            if (accessHint_) Vcs::AccessHint::tooltip(ui_, *accessHint_);
        }
        checkOut(graph_.takeCheckout());
        if (auto file = graph_.takeOpenTab(); !file.empty()) {
            openStudio("DialogueStudio", file);
            if (studio_.has("DialogueStudio", file)) script_.hide();
        }
        if (contextOpen()) {
            auto* widget = stages_.get<WidgetEditor>();
            if (confirming || reviewing || finding || history_.open || play_.playing() || dropdownOpen() ||
                builds_.platforms() || themes_.active() || extensions_.active() || menu_.active()) {
                hierarchyMenu_.close();
                files_.closeMenu();
                revisionMenu_.close();
                graph_.closeMenu();
                dock_.closeMenu();
                if (widget) widget->stage.closeMenu();
            } else {
                pointer.restore(ui_);
                if (!contextMenu) {
                    ui_.mouse.pressed = false;
                    ui_.gestures.pressed = 0;
                }
                auto* input = contextMenu ? window : nullptr;
                if (files_.menuActive()) projectFiles(input, std::nullopt);
                else if (revisionMenu_.active()) {
                    const bool single = revisionPaths_.size() == 1;
                    const bool draft = single && Editor::project.files().drafted(revisionPaths_.front());
                    auto action = revisionMenu_.draw(ui_, input, {.single = single, .draft = draft});
                    if (action != Vcs::FileAction::None) fileActions(std::move(revisionPaths_), action);
                    if (!revisionMenu_.active()) revisionPaths_.clear();
                } else if (graph_.menuActive()) graph_.drawMenu(script_, ui_, input);
                else if (dock_.menuActive()) dock_.drawMenu(input);
                else if (widget && widget->stage.menuActive()) {
                    if (widget->stage.drawMenu(ui_, input)) openSource(widget->path());
                } else {
                    const bool versions = Editor::project.files().active();
                    auto command = hierarchyMenu_.draw(ui_, objectDoc(), input, !editableScene(), versions,
                                                       versions && Editor::project.files().drafted(objectPath()));
                    if (command.revision != Vcs::FileAction::None) fileActions({objectPath()}, command.revision);
                    else if (command.local != HierarchyMenu::Action::None) {
                        hierarchyAction(command.local, hierarchyMenu_.placement());
                        syncStages();
                    }
                }
            }
        }
        drawDropdowns(window, pickingList, pointer);
        if (extensions_.active()) {
            if (finding || history_.open || play_.playing() || builds_.platforms() || themes_.active()) {
                extensions_.close();
            } else {
                pointer.restore(ui_, owner.extensions);
                extensions_.draw(objectDoc(), ui_, owner.extensions ? window : nullptr,
                                 [&](auto& call) { applyExtension(call); });
            }
        }
        if (themes_.active()) {
            if (finding || history_.open || play_.playing() || builds_.platforms()) {
                themes_.cancel(ui_);
            } else {
                pointer.restore(ui_, owner.theme);
                if (auto status = themes_.draw(ui_, owner.theme ? window : nullptr); !status)
                    report(std::move(status), {});
            }
        }
        if (confirming && builds_.confirming()) {
            std::move(dialog).restore(ui_);
            builds_.confirm(ui_, mainWindow, build_, [&] { return save(); },
                            [&](Status status, std::string text) { report(std::move(status), std::move(text)); });
        }
        const bool numeric = !modal && (inspector_.numberHover || inspector_.numberDrag.active());
        if (auto s = docks_.finish(ui_, runtime_); !s) report(std::move(s), {});
        if (mainWindow && !testing_)
            if (auto saved = docks_.save(); !saved) report(std::move(saved), {});
        if (auto status = panels_.finishPointer(window, custom, numeric, ui_.cursor()); !status)
            report(std::move(status), {});
        if (auto result = ui_.finish(); !result)
            return result;
        studioUpdates();
        if (mainWindow && camera != camera_) {
            if (auto result = mainWindow->setCamera(camera.x, camera.y, camera.zoom); !result)
                return result;
            camera_ = camera;
        }
        if (!reviewing && !assetsBusy() && !files_.capturing() && !files_.naming()) {
            if (files_.takeChanges()) indexAssets();
            else if (!ui_.mouse.down && inspector_.activeKey.empty() && stages_.readyToSave() &&
                     assetIndex_.changed()) indexAssets(true);
        }
        auto overlay = [&] {
            auto& scenes = document_.edit.data.scenes;
            const auto index = unsigned(play_.scene());
            if (index < scenes.size())
                DebugGeometry::playing(*debug_.geometry.current(),runtime_,play_,scenes[index]);
        };
        // Keep drawing the game, but don't feed it typing, editor clicks or the close shortcut.
        const bool hold = play_.playing() && (editingPlaySource || script_.active);
        const bool paused = play_.paused;
        if (hold) {
            play_.paused = true;
            play_.step = false;
        }
        auto result = dock_.profilePlay(runtime_, play_, [&] {
            if (!play_.playing()) return debug_.tick(runtime_, play_, overlay);
            if (!visible || !showingPlay()) return tickCovered();
            const bool pointerInput = pointer.mouse.down || pointer.mouse.pressed || pointer.mouse.released ||
                                      pointer.gestures.held || pointer.gestures.pressed || pointer.gestures.wheel;
            const bool focused = wasShowingPlay && window && !hold && !typing && !modal && !choosing &&
                                 !(pointer.gestures.alt && (pointer.mouse.down || pointer.mouse.pressed || pointer.mouse.released)) &&
                                 inspector_.activeKey.empty() && !focus().captured() &&
                                 (!pointerInput || rendered.area.contains(pointer.mouse.x, pointer.mouse.y));
            return runtime_.withGameView(true, focused, [&](auto id) { return ui_.owns(id); },
                                         [&] { return debug_.tick(runtime_, play_, overlay); });
        });
        if (hold) play_.paused = paused;
        if (!result && (play_.playing() || styled_)) {
            if (play_.playing())
                stop();
            asset_.close();
            stages_.rejected(result.error());
            previewFailed_ = true;
            report(std::move(result), {});
            return {};
        }
        return result;
    }

    Status tickCovered() {
        if (!play_.playing()) return play_.tick(runtime_);
        return runtime_.withGameView(false, false, [&](auto id) { return ui_.owns(id); },
                                     [&] { return play_.tick(runtime_); });
    }

  public:
    Workspace(Runtime& runtime, std::filesystem::path path, PlayModules& modules)
        : runtime_(runtime), document_(std::move(path)), modules_(modules), play_(modules, Editor::project.root / "assets", Editor::project.build / "scene-code/import/spline-objects.json"), ui_(runtime) {
        script_.debugMarkers(debug_.code.session.markers);
        script_.onSaved([this](const auto& path) {
            if (path == Editor::project.root / "game.megadrive.json")
                megaDrive_ = MegaDriveInspector::open(Editor::project);
            if (!Editor::project.files().drafted(path)) live_.saved(Editor::project.root, path);
        });
    }
    auto takeCleanup() { return std::move(cleanupOnExit_); }
    ~Workspace() {
        debug_.stopPlay();
        debug_.code.session.stop();
        while (componentFiles_.busy()) finishBuild();
        if (play_.playing())
            (void)play_.stop(runtime_);
    }
    void capture() {
        output_.start();
        standard_.start(output_, 1);
        errors_.start(output_, 2);
    }
    void bindModule(const PlayModules::Lease& api) {
        const bool changed = catalog_.get() != api.get();
        if (changed) style_.reloadCompiled();
        catalog_ = api;
        document_.catalog = catalog_.get();
        if (auto* editor = stages_.get<OriginEditor>()) editor->stage.objects.document.catalog = catalog_.get();
        dialogue_.bind(catalog_.get());
        components_.refresh(*api, document_);
        if (changed) SchemaCatalog::shared().bind(components_.sources());
    }
    void replaceCode() {
        if (!commit()) return;
        components_.closeChoices();
        auto next = modules_.acquire([&](const PlayModules::Lease& candidate) {
            return play_.replaceCode(runtime_, document_.edit.data, candidate);
        });
        if (!next) {
            report(fail("Still playing previous code. " + next.error()), {});
        } else if (catalog_ == *next) {
            report({}, "C++ module is up to date");
        } else {
            bindModule(*next);
            moduleOutdated_ = false;
            report({}, "C++ reloaded. Play state preserved");
        }
    }
    Status reloadModule() {
        auto api = modules_.acquire();
        if (!api) return fail(api.error());
        bindModule(*api);
        return {};
    }
    Status start() {
        if (auto result = reloadModule(); !result)
            return result;
        report(document_.load(), "Ready");
        indexAssets();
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
