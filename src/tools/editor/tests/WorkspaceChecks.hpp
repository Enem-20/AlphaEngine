#pragma once
#include <Alpha/Contracts/IO.hpp>
#include "Workspace.hpp"
#include "SplineChecks.hpp"
#include "WorkspaceMenuChecks.hpp"
#include "ReleasePanelChecks.hpp"
#include "InputActionsChecks.hpp"
#include "DropdownChecks.hpp"
#include "ShaderCanvasChecks.hpp"
#include "BuildConfirmationChecks.hpp"
#include "BuildOperationChecks.hpp"
#include "BuildSelectionChecks.hpp"
#include "PlayEditsChecks.hpp"
#include "PlayReloadChecks.hpp"
#include "PlaySourceChecks.hpp"
#include "AssetRegressionChecks.hpp"
#include "NestedOriginChecks.hpp"
#include "MaterialChecks.hpp"
#include "SelectionChecks.hpp"
#include "ComponentFileChecks.hpp"
#include "LspEditsChecks.hpp"
#include "CodeHintChecks.hpp"
#include "CodeUndoChecks.hpp"
#include "LinkedSaveChecks.hpp"
#include "CodeLayoutChecks.hpp"
#include "CodeHighlightChecks.hpp"
#include "CrossSymbolChecks.hpp"
#include "SchemaChecks.hpp"
#include "StudioChecks.hpp"
#include "CodeCallChecks.hpp"
#include "IncludeDirectiveChecks.hpp"
#include "CodeNavigationChecks.hpp"
#include "CodeInteractionChecks.hpp"
#include "ProjectAssetChecks.hpp"
#include "AssetRegistryChecks.hpp"
#include "AssetRelinkerChecks.hpp"
#include "AssetMoveChecks.hpp"
#include "AssetFingerprintChecks.hpp"
#include "ExternalAssetChecks.hpp"
#include "WidgetGroupChecks.hpp"
#include "ThemeChecks.hpp"
#include "FilterChecks.hpp"
#include "SceneToolbarChecks.hpp"
#include "InspectorUnitsChecks.hpp"
#include "NetworkInspectorChecks.hpp"
#include "ObjectReferenceChecks.hpp"
#include "ComponentGroupChecks.hpp"
#include "MegaDriveChecks.hpp"
#include "PlatformModeChecks.hpp"
#include "ExtensionChecks.hpp"
#include "ProfilerChecks.hpp"
#include "EcsDebugChecks.hpp"
#include "FrameDebuggerChecks.hpp"
#include "SimulationDebuggerChecks.hpp"
#include "NativeDebuggerChecks.hpp"
#include "DebugToolsChecks.hpp"
#include "DebugGameViewChecks.hpp"
#include "ProfilerDockChecks.hpp"
#include "DockViewportChecks.hpp"
#include "DockDragChecks.hpp"
#include "WorkspaceDockChecks.hpp"
#include "RetainedCodeChecks.hpp"
#include "MixedViewChecks.hpp"
#include "HierarchyChecks.hpp"
#include "SceneCompositionChecks.hpp"
#include <thread>

namespace Editor {
struct WorkspaceChecks {
    Workspace& w;

    static Status checkBuildCleanup(const std::filesystem::path& root) {
        namespace fs = std::filesystem;
        EditorProject project;
        project.root = root;
        project.build = root / "build/linux-editor";
        auto cache = [&](const fs::path& dir, const fs::path& owner) {
            std::error_code ec;
            fs::create_directories(dir, ec);
            Alpha::IO::OutputFile(dir / "CMakeCache.txt") << "CMAKE_HOME_DIRECTORY:INTERNAL=" << owner.generic_string() << '\n';
            Alpha::IO::OutputFile(dir / "output.bin") << "binary";
        };
        auto game = root / "build/editor-game-release";
        auto other = root / "build/foreign";
        auto outside = root / "keep";
        cache(game, root);
        cache(other, game);
        cache(project.build, root);
        cache(outside, root);
        Alpha::IO::OutputFile(project.build / "editor.layout") << "layout";
        Alpha::IO::OutputFile(project.build / "editor.dock") << "Profiler GPU 1";
        std::error_code ec;
        fs::create_directory_symlink(outside, root / "build/link", ec);
        fs::create_directory_symlink(outside, game / "inside", ec);
        BuildCleanup all(project);
        if (!all.scan() || all.paths().size() != 2 || !all.exits()) return fail("Incorrect build selection");
        auto selected = all;
        selected.retain([&](const auto& path) { return path == game; });
        if (selected.exits()) return fail("Standalone cleanup requested exit");
        auto log = [](const auto&) {};
        cache(project.build, game);
        if (all.run(log) || !fs::exists(game / "output.bin")) return fail("Clean accepted a changed cache");
        cache(project.build, root);
        if (!selected.run(log) || fs::exists(game) || !fs::exists(other / "output.bin") ||
            !fs::exists(outside / "output.bin") || !fs::exists(project.build / "output.bin"))
            return fail("Cleanup escaped selection");
        if (!all.scan() || !all.run(log) || fs::exists(project.build / "CMakeCache.txt") ||
            !fs::exists(project.build / "editor.layout") || !fs::exists(project.build / "editor.dock"))
            return fail("Module cleanup lost layout or retained cache");
        return {};
    }

    Status checkPlatformPanel(const std::filesystem::path& root) {
        std::error_code error;
        std::filesystem::create_directories(root, error);
        PlatformPanel panel;
        if (auto status = panel.open(root, Editor::project.build); !status) return status;
        auto press = [&](int x, int y, std::string text = {}) {
            w.ui_.begin(nullptr);
            w.ui_.mouse.x = x;
            w.ui_.mouse.y = y;
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            std::vector<TextInput::Input> events;
            if (!text.empty()) events.push_back({{}, std::move(text)});
            return panel.draw(w.ui_, events, nullptr);
        };
        press(245, 188);
        press(440, 132);
        press(140, 655);
        press(140, 690, "custom");
        press(144, 130);
        press(1030, 66);
        press(1110, 24);
        if (!panel.saved()) return fail("Cannot apply profile from Platforms");
        PlatformProfiles result;
        if (auto status = result.open(root, Editor::project.build); !status) return status;
        if (result.active.at("ps1") != "custom" || result.mode("custom","GAMEPAD") != "OFF")
            return fail("Platform settings did not lock desktop input");
        GameBuildPlan available(Editor::project, result);
        if (available.recipes.at("ps1").error.empty() &&
            (!result.builds.contains("ps1") || !result.builds.contains("custom") || !result.builds.contains(result.host)))
            return fail("Console checkbox did not queue both profiles");
        press(410, 24);
        press(1160, 66);
        auto csv = readDocumentFile(root / "build/platform-comparison.csv");
        if (!csv || *csv != PlatformComparison(result).csv()) return fail("Invalid exported platform comparison");
        press(290, 24);
        auto output = root / "build/ps1";
        std::filesystem::create_directories(output, error);
        Alpha::IO::OutputFile(output / "CMakeCache.txt") << "CMAKE_HOME_DIRECTORY:INTERNAL=" << root.generic_string() << '\n';
        press(1030, 784);
        press(132, 66);
        if (!press(1170, 784) || !press(120, 24) || panel.takeCleanup())
            return fail("Clean confirmation or cancellation failed");
        press(1030, 784);
        press(132, 66);
        if (!press(1170, 784) || press(1170, 784)) return fail("Clean request missing");
        auto cleanup = panel.takeCleanup();
        if (!cleanup || cleanup->paths().size() != 1 || cleanup->paths().front() != output || panel.buildRequested())
            return fail("Clean started a build or selected the wrong directory");
        panel = PlatformPanel{};
        if (auto status = panel.open(root, Editor::project.build); !status) return status;
        press(440, 192);
        if (!press(1210, 24) || press(1210, 24)) return fail("Unsaved platform changes not confirmed");
        return {};
    }

    static Status checkPlatforms(const std::filesystem::path& root) {
        std::error_code ec;
        std::filesystem::create_directories(root, ec);
        PlatformProfiles profiles;
        if (auto s = profiles.open(root,Editor::project.build); !s) return s;
        if (profiles.set("ps1","HOT_RELOAD","ON") || profiles.set("ps1","PHYSICS_2D","ON") ||
            profiles.set("ps1","SCRIPT_MODULES","ON") || profiles.clone("ps1","../invalid"))
            return fail("Unsupported platform settings accepted");
        if (!profiles.clone("linux","portable") || !profiles.set("portable","GAMEPAD","ON") ||
            !profiles.clone("portable","second") || !profiles.set("portable","GAMEPAD","OFF") ||
            profiles.mode("second","GAMEPAD")!="ON") return fail("Profile copy is not independent");
        profiles.active["linux"]="second";
        profiles.builds = {"second", "ps1", "linux"};
        if (auto s = profiles.save(); !s) return s;
        PlatformProfiles loaded;
        if (auto s = loaded.open(root,Editor::project.build); !s) return s;
        if (loaded.builds != profiles.builds || loaded.active.at("linux")!="second" || loaded.mode("second","GAMEPAD")!="ON" ||
            loaded.profiles.at("second").overrides.size() != loaded.labels.size() ||
            !PlatformComparison(loaded).csv().contains("Unavailable")) return fail("Profile persistence failed");
        GameBuildPlan plan(Editor::project, loaded);
        for (const auto& [base, target] : loaded.targets) {
            if (target.externalTarget.empty()) continue;
            auto arm = plan.job(Editor::project, loaded, base);
            if (!arm.prepare.empty() || arm.directory == plan.job(Editor::project, loaded, loaded.host).directory ||
                !std::ranges::contains(arm.configure, "-DALPHA_MANAGED_TARGET=" + target.externalTarget) ||
                !std::ranges::contains(arm.configure, "-DALPHA_GAME_PROFILE=" + base) || !arm.memory.empty())
                return fail("Incorrect ARM target or desktop SDK fallback");
        }
        const auto debug = plan.debug(Editor::project,loaded);
        if (debug.id != loaded.active.at(loaded.host) ||
            debug.directory == plan.job(Editor::project,loaded,loaded.host).directory ||
            !std::ranges::contains(debug.configure,std::string("-DCMAKE_BUILD_TYPE=Debug")) ||
            !std::ranges::contains(debug.configure,std::string("-DALPHA_EDITOR=OFF")) ||
            !std::ranges::contains(debug.configure,std::string("-DALPHA_LTO=OFF")))
            return fail("Debugger must build a separate host game with symbols");
        plan.recipes["ps1"].error.clear();
        plan.recipes["linux"].error.clear();
        PlatformTree tree;
        tree.rebuild(loaded, plan);
        bool console = false;
        tree.visit([&](const auto& row) {
            if (row.path == "all/consoles/playstation" && row.group()) {
                console = row.checked(loaded) == 1;
                row.toggle(loaded);
            }
        });
        if (!console || loaded.builds != std::set<std::string>{"linux", "second"})
            return fail("Console group changed desktop selection");
        auto ps = plan.job(Editor::project, loaded, "ps1");
        auto custom = plan.job(Editor::project, loaded, "second");
        if (ps.compile.back() != Editor::project.name + "Disc" || ps.memory.empty() ||
            custom.directory == plan.job(Editor::project, loaded, "linux").directory ||
            !std::ranges::contains(custom.configure, std::string("-DALPHA_GAME_PROFILE=second")))
            return fail("Incorrect build job or shared cache");
        auto file = root / "sample.memory";
        if (auto s = writeDocumentFile(file, "RAM1 2097152 1048576 262144\n"); !s) return s;
        auto ram = BuildMemory::read(file);
        if (!ram || ram->free() != 1048576 || !ram->budget().contains("768.0 KiB"))
            return fail("Invalid memory report");
        if (auto s = writeDocumentFile(file, "RAM1 4096 6000 0\n"); !s) return s;
        if (BuildMemory::read(file)) return fail("Invalid memory report accepted");
        auto batch = Editor::project;
        batch.root = root;
        loaded.builds = {"ps1", "second"};
        auto disc = plan.job(batch, loaded, "ps1");
        std::filesystem::create_directories(disc.directory, ec);
        if (auto s = writeDocumentFile(disc.memory, "RAM1 2097152 1048576 262144\n"); !s) return s;
        Output output;
        BuildReport report;
        auto status = GameBuild(output, report).run(batch, loaded, plan, [&](const auto& args) -> Status {
            if (args == disc.compile) return fail("Disc failure");
            return {};
        });
        if (status || report.size() != 2 || report.front().error.empty() || report.front().memory ||
            !report.back().error.empty()) return fail("Build queue stopped or reused stale RAM data");
        output.flush();
        const auto& lines = output.lines;
        if (lines.size() < 4 || !lines.back().tableColumns || lines.back().source != Output::Build ||
            !lines.back().text.ends_with("OK") || !lines[lines.size()-2].text.ends_with("FAILED") ||
            !lines[lines.size()-3].heading || lines[lines.size()-3].text.contains("Used"))
            return fail("Incomplete build table or stale memory columns");
        report.front().memory = BuildMemory{2097152, 1966080, 262144};
        output.clear();
        output.table(Output::Build, BuildTable::format(report));
        output.flush();
        if (lines.size() != 4 || !lines[0].text.contains("KiB") || !lines[2].text.ends_with("-128.0") ||
            lines[2].text.size() != lines[3].text.size() || lines[2].text.size() != lines[1].tableColumns ||
            lines[2].text.find("FAILED") != lines[3].text.find("OK") || !lines[3].text.ends_with("-"))
            return fail("Incorrect RAM margin or misaligned build table");
        if (auto s = PlatformPort::create(root,loaded,"second","testport"); !s) return s;
        if (PlatformPort::create(root,loaded,"second","testport") ||
            !std::filesystem::exists(root/"platforms/testport/Platform.cmake"))
            return fail("Unsafe platform generation");
        if (auto s = writeDocumentFile(root/"game.platforms.json","{}"); !s) return s;
        if (loaded.save()) return fail("External profile change was lost");
        return {};
    }

    static Status checkAttachments() {
        Document doc({});
        auto& scene = doc.edit.scene();
        scene.append({"Twin", "Rectangle"});
        scene.append({"Twin", "Rectangle"});
        doc.edit.index = 0;
        const auto pending = PendingAttachment::capture(doc, "Speed");
        doc.edit.index = 1;
        auto* target = pending.resolve(doc);
        if (target != &scene.objects.front()) return fail("Pending component followed selection");
        using Action = ComponentAttachment;
        PlayApi api{};
        api.allow = [](const auto& entry, const auto&) { return entry.type != "Denied"; };
        doc.catalog = &api;
        if (Action::apply(doc, *target, {"Camera3D"}) || Action::apply(doc, *target, {"RigidBody3D"}) ||
            Action::apply(doc, *target, {"Denied"}) || doc.dirty)
            return fail("Forbidden component changed history");
        if (auto status = Action::apply(doc, *target, {"Speed"}); !status) return status;
        auto revision = doc.revision();
        if (pending.resolve(doc) || Action::apply(doc, *target, {"Speed"}) || doc.revision() != revision ||
            !scene.objects.back().components.empty()) return fail("Invalid component target or duplicate");
        doc.undo();
        if (!doc.edit.scene().objects.front().components.empty() || pending.resolve(doc))
            return fail("Attachment survived undo or stale request was reused");
        doc.undo(true);
        if (doc.edit.scene().objects.front().components.size() != 1) return fail("Attachment redo failed");
        return {};
    }

    static Status checkShortcuts() {
        using Alpha::Engine::Key;
        using Cmd = EditorCommand;
        static_assert(EditorKeys::history(Key::Z, false) == Cmd::Undo);
        static_assert(EditorKeys::history(Key::Z, true) == Cmd::Redo);
        static_assert(EditorKeys::history(Key::Y, false) == Cmd::Redo);
        static_assert(EditorKeys::history(Key::S, true) == Cmd::None);
        TransformTool tool;
        Navigation navigation;
        bool snap{};
        int queries{};
        auto spatial = [&] { ++queries; return false; };
        auto press = [&](Key key) {
            return SceneShortcuts::handle([&](Key k) { return k == key; }, tool, navigation, spatial, snap);
        };
        if (press(Key{}) || queries) return fail("Idle shortcuts queried the scene");
        if (!press(Key::E) || tool.mode() != TransformTool::Mode::Rotate || press(Key::X))
            return fail("Unexpected 2D transform shortcut");
        navigation.mode = Navigation::Look;
        if (press(Key::S) || snap) return fail("Fly movement toggled snap");
        navigation.mode = Navigation::Idle;
        if (!press(Key::S) || !snap || !press(Key::F) || !navigation.focus)
            return fail("Scene shortcuts failed");
        return {};
    }

    static Status checkTiles() {
        PreviewTiles target;
        GameFrame frame;
        Box area{8,9,258,32};
        if (!target.begin(area)) return fail("Cannot begin tile check");
        DrawCommand triangle{{{254,0},{258,0},{258,4},{258,4}},0x2488cc};
        if (!target.submit(triangle) || !target.present(frame,area)) return fail("Cannot draw across tiles");
        auto result = frame.frame();
        if (result.count!=2 || result.commands[1].points[2].x!=266 || result.commands[1].w!=2)
            return fail("Preview tile bounds");
        auto* page = result.texture(result.commands[1].surface.page);
        if (!page || !page->rgba || page->rgba[0]!=0x24 || page->rgba[1]!=0x88 || page->rgba[2]!=0xcc ||
            page->rgba[3]!=255 || page->rgba[256*5*4+3]) return fail("Preview tile color");
        return {};
    }
    Status checkOriginControls() {
        using Key = Alpha::Engine::Key;
        struct Keys {
            Key key;
            bool ctrl{};
            bool isKeyPressed(Key code) const { return key == code; }
            bool isKeyDown(Key code) const { return ctrl && code == Key::LeftCtrl; }
        };
        auto key = [&](Key k, bool ctrl = false) {
            Keys keys{k, ctrl};
            w.keyboard(keys);
        };
        auto& tools = w.objects();
        auto& doc = tools.document;
        auto& edit = doc.edit;
        const auto projectHead = w.document_.revision();
        const auto count = edit.scene().objects.size();
        if (!w.origin() || edit.index != 0 || !tools.edits.protectedSelection())
            return fail("Missing Origin root protection");
        key(Key::Delete);
        if (tools.edits.duplicate() || edit.scene().objects.size() != count || tools.edits.reparent(0, 1))
            return fail("Origin root mutation");
        w.ui_.begin(nullptr);
        w.hierarchy(250, 580);
        key(Key::Down);
        if (edit.index != 1) return fail("Origin arrow navigation");
        key(Key::F2);
        if (w.inspector_.activeKey != "Name") return fail("Origin rename shortcut");
        key(Key::Escape);
        key(Key::E);
        if (tools.view.transform.mode() != TransformTool::Mode::Rotate) return fail("Origin rotation shortcut");
        auto moved = tools.edits.reparent(2, 0);
        if (!moved || !*moved) return fail("Origin sibling setup");
        w.select(2, true);
        if (edit.selection().size() != 2) return fail("Origin multi-selection");
        key(Key::D, true);
        if (edit.selection().size() != 2 || edit.scene().objects.size() != count + 2)
            return fail("Origin group duplication");
        key(Key::Delete);
        if (edit.scene().objects.size() != count) return fail("Origin group deletion");
        key(Key::Insert);
        if (!edit.object() || edit.object()->parent != edit.scene().objects[0].id)
            return fail("New Origin object escaped root");
        w.reparent(edit.index, 1);
        if (edit.object()->parent != edit.scene().objects[1].id) return fail("Origin reparent");
        key(Key::U, true);
        if (edit.object()->parent != edit.scene().objects[0].id) return fail("Origin detach");
        w.dropAsset(Editor::project.root / "assets/materials/example.mat", true, 0, 0);
        if (edit.object()->material != "materials/example.mat") return fail("Origin material drop");
        const bool old = std::exchange(w.componentView_, false);
        auto click = [&](int y, bool drag = false) {
            w.ui_.begin(nullptr);
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            w.ui_.mouse.down = drag;
            w.ui_.mouse.x = w.panels_.right + 110;
            w.ui_.mouse.y = y;
            w.inspector(nullptr);
        };
        const auto layout = ObjectInspector::layout(*edit.object(), true, true);
        click(layout.bottom2D(true) + 80);
        if (!w.components_.materials.active()) return fail("Missing Origin material picker");
        w.components_.materials.close();
        const auto scrollInspector = [&](int x, int y, int step) {
            w.ui_.begin(nullptr);
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            w.ui_.mouse.x = x;
            w.ui_.mouse.y = y;
            w.ui_.gestures = {.wheelX = float(x), .wheelY = float(y), .rows = step};
            const int right = w.panels_.right;
            w.ui_.region({800, 50, 320, 437}, right, 40, right + 320, 500, [&] { w.inspector(nullptr); });
        };
        for (int step : {60, 3, 0}) {
            scrollInspector(910, 430, step);
            if (!w.components_.materials.active()) return fail("Compact Origin inspector scroll bounds");
            w.components_.materials.close();
        }
        const auto x = edit.object()->x;
        click(layout.axes2D() + 31, true);
        auto& drag = w.inspector_.numberDrag;
        if (!drag.active()) return fail("Origin number drag");
        w.ui_.mouse.x += 20;
        if (!drag.update(doc, w.ui_.mouse, 1., [](auto&, auto&) {}) || edit.object()->x == x)
            return fail("Origin drag preview");
        drag.cancel(doc);
        if (edit.object()->x != x) return fail("Origin drag cancel");
        scrollInspector(1060, 450, 60);
        if (w.components_.adding() || w.components_.materials.active())
            return fail("Component frame intercepted a click");
        scrollInspector(1060, 460, 0);
        if (!w.components_.adding() || w.inspector_.activeKey != "Search")
            return fail("Missing Origin component search");
        key(Key::Escape);
        auto& components = edit.object()->components;
        components.push_back({"Example", {{"value", 3}}});
        click(222);
        if (w.inspector_.activeKey != "Example.value") return fail("Origin component numeric input");
        key(Key::Escape);
        w.ui_.begin(nullptr);
        w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
        w.ui_.mouse.x = w.ui_.width - 40;
        w.ui_.mouse.y = 198;
        w.inspector(nullptr);
        if (!components.empty()) return fail("Origin component removal");
        w.componentView_ = old;
        if (!w.origin() || w.document_.revision() != projectHead) return fail("Origin edits leaked into project");
        return {};
    }
    Status checkHierarchy(const std::filesystem::path& file) {
        Document doc(file);
        doc.catalog = w.document_.catalog;
        auto run = [&](const std::string& body) -> Status {
            EditorFrame f(doc, w.components_, w.script_, w.ui_, w.play_, w.runtime_, nullptr);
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
        if (broken.validate(validator(doc.catalog)))
            return fail("Orphan accepted");
        child.parent = scene.objects[2].id;
        if (broken.validate(validator(doc.catalog)))
            return fail("Cycle in file accepted");
        child.id = scene.objects[1].id;
        child.parent = 0;
        if (broken.validate(validator(doc.catalog)))
            return fail("Duplicate object id accepted");
        if (auto result = w.play_.play(w.runtime_, doc.edit.data, doc.edit.page); !result)
            return result;
        auto* root = w.play_.object(w.runtime_, 1);
        auto* leaf = w.play_.object(w.runtime_, 2);
        if (!root || !leaf)
            return fail("Missing child instance");
        root->transform().position.x += 8;
        if (auto status = w.play_.tick(w.runtime_); !status)
            return status;
        if (leaf->transform().position.x != 151)
            return fail("Play hierarchy translation");
        if (auto result = checkSimulationPlayback(w.play_, w.runtime_); !result)
            return result;
        if (auto result = w.play_.stop(w.runtime_); !result)
            return result;
        w.ui_.reset();
        if (scene.objects[2].x != 143)
            return fail("Play leaked hierarchy edits");
        auto spatial = Scene{"3D", {}};
        spatial.append(Object{"Cube", "Cube", 0, 0, 100, 100, "#61b2de"});
        spatial.append(Object{"Child", "Cube", 0, 0, 100, 100, "#61b2de"}, 0);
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
        spatial.unitAlias = "ft";
        auto captured = Authoring::Origin<LevelFormat>::capture(spatial, 0);
        if (!captured || captured->unitAlias != "ft" || captured->unitScale != 2.5)
            return fail("Origin lost scene units");
        if (!spatial.stored(3.75, units) || units != 150 || spatial.display(units) != 3.75 ||
            spatial.objects.front().placement().transform().scale.z != 1.f)
            return fail("3D scene units");
        doc.edit.index = 1;
        doc.edit.object()->material = "materials/check.mat";
        if (auto result = Origin::create(doc); !result)
            return result;
        const auto name = doc.edit.object()->origin;
        if (auto s = checkOriginSession(doc, name); !s) return s;
        {
            AssetStages editors;
            editors.open(std::make_unique<OriginEditor>(w.ui_));
            auto& isolated = editors.get<OriginEditor>()->stage;
            auto head = doc.history().head();
            if (auto status = isolated.open(doc, name); !status) return status;
            {
                Creator screen;
                screen.choose(Creator::Screen);
                CodeDocument page;
                page.path = "test.ui.lua";
                page.text = screen.source();
                auto widget = std::make_unique<WidgetEditor>();
                if (auto result = widget->stage.open({0, {}, page.path, {}}, page, {0, 0, 320, 240}); !result)
                    return result;
                editors.open(std::move(widget));
                if (editors.field() != &editors.get<WidgetEditor>()->stage.field || editors.sceneNavigation())
                    return fail("Nested UI lost focus to Origin");
                bool closed{};
                editors.escape([&] { closed = true; });
                if (closed || editors.get<WidgetEditor>() || editors.field() != nullptr ||
                    !editors.sceneNavigation() || head != doc.history().head())
                    return fail("Closing UI changed the parent Origin");
            }
            if (isolated.scene().objects.size() != doc.edit.scene().branch(doc.edit.index).size())
                return fail("Origin preview contains unrelated objects");
            auto render = [&](const std::string& asset) -> Status {
                auto next = std::make_unique<OriginEditor>(w.ui_);
                if (auto result = next->stage.open(doc, asset); !result) return result;
                w.stages_.open(std::move(next));
                w.runtime_.draw().begin();
                w.ui_.begin(nullptr);
                auto result = w.viewport({200, 40, 360, 302}, true, true);
                if (result && asset == name) result = checkOriginControls();
                if (asset != name && result) {
                    auto& tools = w.objects();
                    auto& edit = tools.document.edit;
                    if (!edit.scene().spatial() || tools.edits.hiddenId < 0) return fail("Missing preview camera");
                    tools.select({0, 1, 2}, 2, 0);
                    if (edit.index != 1 || edit.selection().size() != 2 || tools.edits.reparent(1, 2))
                        return fail("Preview camera is editable");
                }
                w.closeStages();
                if (!result) return result;
                if (!w.runtime_.draw().frame().count) return fail("Empty Origin stage");
                return {};
            };
            if (auto status = render(name); !status) return status;
            {
                auto model = serialize(spatial, "json");
                if (!model) return fail(model.error());
                const auto file = doc.originFile("check3d.origin.json");
                if (auto result = Creator::create(file, *model); !result) return result;
                auto result = render("check3d.origin.json");
                std::error_code ec;
                std::filesystem::remove(file, ec);
                if (!result) return result;
            }
            isolated.scene().objects.front().x++;
            if (doc.history().head() != head || doc.edit.object()->x == isolated.scene().objects.front().x)
                return fail("Origin preview changed source");
        }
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
            doc.edit.scene().objects[1].color = "#aabbcc";
            const auto originalHead = doc.history().head();
            auto nextEditor = std::make_unique<OriginEditor>(w.ui_);
            auto& editor = nextEditor->stage;
            if (auto status = editor.open(doc, name); !status) return status;
            w.stages_.open(std::move(nextEditor));
            const auto previous = editor.scene().objects.front().color;
            const auto previousView = std::exchange(w.componentView_, false);
            w.ui_.begin(nullptr);
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            w.ui_.mouse.x = w.panels_.right + 110;
            w.ui_.mouse.y = ObjectInspector::layout(*w.objectDoc().edit.object(), true, true).bottom2D(true) + 38;
            w.ui_.gestures = {.wheelX = w.ui_.mouse.x, .wheelY = w.ui_.mouse.y, .rows = 3};
            w.inspector(nullptr);
            if (w.inspector_.activeKey != "Color") return fail("Origin color moved or not editable");
            w.inspector_.draft = "#123456";
            w.commit();
            w.componentView_ = previousView;
            if (!editor.sync(doc) || !matches() ||
                doc.edit.data.scenes.front().objects[1].color != "#123456" ||
                doc.edit.object()->color != "#123456")
                return fail("Origin instance sync");
            if (doc.edit.scene().objects[1].color != "#aabbcc") return fail("Lost Origin child override");
            const auto editedHead = doc.history().head();
            if (auto result = editor.undo(false); !result) return result;
            if (doc.history().head() != originalHead || doc.edit.scene().objects[1].color != "#aabbcc")
                return fail("Origin undo created an edit");
            if (!editor.sync(doc) || doc.edit.object()->color != previous) return fail("Origin edit undo");
            if (auto result = editor.undo(true); !result) return result;
            if (doc.history().head() != editedHead || doc.edit.scene().objects[1].color != "#aabbcc")
                return fail("Origin redo lost override");
            if (!editor.sync(doc) || doc.edit.object()->color != "#123456") return fail("Origin edit redo");
            const auto originSize = editor.scene().objects.size();
            w.hierarchyAction(HierarchyMenu::Action::Empty2D);
            if (!editor.sync(doc) || editor.scene().objects.size() != originSize + 1 ||
                editor.scene().objects.back().parent != editor.scene().objects.front().id)
                return fail("Hierarchy creation in Origin");
            if (!editor.undo(false) || doc.history().head() != editedHead || editor.scene().objects.size() != originSize)
                return fail("Origin hierarchy Undo");
            if (!editor.undo(true) || editor.scene().objects.size() != originSize + 1 || !editor.undo(false))
                return fail("Origin hierarchy Redo");
            {
                auto base = editor.scene();
                auto& obj = base.objects[1];
                obj.components.push_back({"Preview", {{"left", 1}, {"right", 2}}});
                auto local = base, incoming = base;
                local.objects.front().origin = name;
                for (auto& node : local.objects)
                    node.originNode = node.id;
                local.objects[1].components.back().fields[0].value = 8;
                local.objects[1].material = "materials/local.mat";
                incoming.objects[1].components.back().fields[1].value = 9;
                incoming.objects[1].material = "materials/base.mat";
                auto merged = local;
                OriginMerge merge(base, incoming);
                if (!merge.prepare() || !merge.apply(merged, local, name, 0)) return fail("Component merge");
                auto& child = merged.objects[1];
                auto& fields = child.components.back().fields;
                if (fields[0].value != 8 || fields[1].value != 9 || child.material != "materials/local.mat")
                    return fail("Lost Origin component or material override");
            }
            auto reduced = editor.scene();
            reduced.erase(1);
            if (Origin::update(doc, name, reduced) || doc.history().head() != editedHead ||
                doc.edit.scene().objects[1].color != "#aabbcc")
                return fail("Origin deletion discarded local overrides");
            if (auto result = editor.undo(false); !result) return result;
            auto expanded = editor.scene();
            w.closeStages();
            expanded.append({"Extra", "Rectangle", 10, 10, 10, 10, "#ffffff"}, 0);
            if (auto status = Origin::update(doc, name, expanded); !status) return status;
            auto fork = doc.history().head();
            if (doc.edit.scene().objects.size() != 4) return fail("Origin append");
            doc.checkout(editedHead);
            if (doc.edit.scene().objects.size() != 3 || doc.edit.object()->color != "#123456" ||
                doc.edit.scene().objects[1].color != "#aabbcc")
                return fail("Origin branch undo");
            doc.checkout(fork);
            if (doc.edit.scene().objects.size() != 4 || doc.edit.object()->color != previous)
                return fail("Origin branch redo");
            doc.checkout(editedHead);
            w.ui_.begin(nullptr);
            if (auto result = doc.save(); !result) return result;
            if (auto result = doc.load(); !result) return result;
            if (doc.edit.data.scenes[1].objects[1].color != "#aabbcc" ||
                !doc.edit.data.scenes[1].objects[1].originNode)
                return fail("Lost saved Origin override");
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
    Status checkCodeTools(const std::filesystem::path& file) {
        auto path = file.parent_path() / "hierarchy" / "editing.lua";
        std::string original = "local a = 'тест'\nlocal b = 'тест'\nreturn a";
        if (auto status = writeDocumentFile(path, original); !status) return status;
        ScriptInspector editor;
        editor.browse(path);
        const auto& d = editor.document();
        auto key = [&](Alpha::Engine::Key code, Alpha::Engine::KeyModifier mod = {}) {
            TextInput::Input event;
            event.key.scancode = code;
            event.key.mod = mod;
            editor.input(event);
        };
        auto type = [&](std::string text) { editor.input({{}, std::move(text)}); };
        auto& surface = w.ui_;
        surface.begin(nullptr);
        surface.mouse = {.x = 1151, .y = 110, .pressed = true, .inside = true};
        surface.gestures.twice = true;
        editor.draw(surface, 1000);
        if (d.selection() != "тест") return fail("Double-click word selection failed");
        surface.begin(nullptr);
        surface.mouse = {.x = 1070, .y = 130, .pressed = true, .inside = true};
        surface.gestures.thrice = true;
        editor.draw(surface, 1000);
        if (d.selection() != "local b = 'тест'\n") return fail("Triple-click line selection failed");
        editor.selectText(0, 0);
        surface.begin(nullptr);
        surface.mouse = {.x = 1080, .y = 110, .inside = true};
        surface.gestures.pressed = Editor::RightButton;
        editor.draw(surface, 1000);
        surface.begin(nullptr);
        surface.mouse = {.x = 1090, .y = 190, .pressed = true, .inside = true};
        editor.draw(surface, 1000);
        surface.begin(nullptr);
        if (d.selection() != original) return fail("Context menu Select All failed");
        key(Alpha::Engine::Key::Home, Alpha::Engine::KeyModifier::Control);
        key(Alpha::Engine::Key::H, Alpha::Engine::KeyModifier::Control);
        type("тест");
        if (d.selection() != "тест" || d.row(d.cursor)) return fail("Unicode search failed");
        key(Alpha::Engine::Key::F3, Alpha::Engine::KeyModifier::Shift);
        if (d.row(d.cursor) != 1) return fail("Reverse search failed");
        key(Alpha::Engine::Key::F3);
        if (d.row(d.cursor)) return fail("Search did not wrap");
        key(Alpha::Engine::Key::Tab);
        type("ok");
        key(Alpha::Engine::Key::Enter);
        if (d.text != "local a = 'ok'\nlocal b = 'тест'\nreturn a") return fail("Single replace failed");
        key(Alpha::Engine::Key::Z, Alpha::Engine::KeyModifier::Control);
        key(Alpha::Engine::Key::H, Alpha::Engine::KeyModifier::Control);
        key(Alpha::Engine::Key::Tab);
        type("value");
        key(Alpha::Engine::Key::Enter, Alpha::Engine::KeyModifier::Control);
        if (d.text != "local a = 'value'\nlocal b = 'value'\nreturn a") return fail("Replace all failed");
        key(Alpha::Engine::Key::Z, Alpha::Engine::KeyModifier::Control);
        if (d.text != original || editor.dirty()) return fail("Replace all undo failed");
        key(Alpha::Engine::Key::G, Alpha::Engine::KeyModifier::Control);
        type("3");
        key(Alpha::Engine::Key::Enter);
        if (d.cursor != original.find("return")) return fail("Line navigation failed");
        key(Alpha::Engine::Key::Home, Alpha::Engine::KeyModifier::Control | Alpha::Engine::KeyModifier::Shift);
        key(Alpha::Engine::Key::Tab);
        if (d.text != "    local a = 'тест'\n    local b = 'тест'\nreturn a") return fail("Block indent failed");
        key(Alpha::Engine::Key::Tab, Alpha::Engine::KeyModifier::Shift);
        if (d.text != original) return fail("Block outdent failed");
        key(Alpha::Engine::Key::A, Alpha::Engine::KeyModifier::Control);
        type("ui:wi");
        if (d.hint() != "ui:widget(id, key)") return fail("Lua widget hint failed");
        auto complete = [&](std::string source, std::string_view choice, std::string_view hint) {
            key(Alpha::Engine::Key::A, Alpha::Engine::KeyModifier::Control);
            type(std::move(source));
            return !d.choices.empty() && d.choices.front() == choice && d.hint() == hint;
        };
        if (!complete("ui:att", "attach", "ui:attach(child, parent)") ||
            !complete("ui:mount(Canvas{Label{wrapT", "wrapText", "Label.wrapText  bool") ||
            !complete("ui:widget('hud','title'):getComponent('Label').tex", "text", "Label.text  string"))
            return fail("UI member completion failed");
        editor.replaceAll("--[=[example\nui:widget('btn')\n]=]");
        auto position = d.text.find("ui:");
        if (position == d.text.npos || d.token(position, d.end(position)) != Palette::codeComment)
            return fail("Lua block comment highlighting failed");
        key(Alpha::Engine::Key::A, Alpha::Engine::KeyModifier::Control);
        type("ui:mo");
        if (d.hint() != "ui:mount(root)") return fail("Lua API hint failed");
        key(Alpha::Engine::Key::Tab);
        if (d.text != "ui:mount") return fail("Lua API completion failed");
        type("({})");
        key(Alpha::Engine::Key::Left);
        key(Alpha::Engine::Key::Left);
        key(Alpha::Engine::Key::Enter);
        if (d.text != "ui:mount({\n    \n})" || d.column(d.cursor) != 4) return fail("Smart newline failed");
        CodeDiagnostics diagnostics;
        editor.replaceAll("local a = 1\nlocal b = )");
        diagnostics.update(d, true);
        if (diagnostics.row() != 1) return fail("Lua diagnostic position failed: " + diagnostics.message());
        editor.replaceAll("error('must never run')");
        diagnostics.update(d, true);
        if (!diagnostics.message().empty()) return fail("Lua check executed script");
        CodeDocument cppSource;
        auto header = path.parent_path() / "runtime.hpp";
        if (auto result = writeDocumentFile(header, "void draw(Runtime& runtime) { }"); !result) return result;
        if (auto result = cppSource.open(header); !result) return result;
        cppSource.move(cppSource.text.find('}'));
        cppSource.replace("runtime.");
        cppSource.suggest();
        if (std::find(cppSource.choices.begin(), cppSource.choices.end(), "draw") == cppSource.choices.end() ||
            std::find(cppSource.choices.begin(), cppSource.choices.end(), "create") != cppSource.choices.end())
            return fail("Missing or invalid runtime members");
        cppSource.replace("dr");
        cppSource.suggest();
        if (cppSource.hint() != "runtime.draw()") return fail("Missing runtime signature");
        cppSource.accept();
        if (!cppSource.text.ends_with("runtime.draw}")) return fail("Invalid runtime completion");
        auto root = path.parent_path() / "search";
        {
            CodeDocument widgets;
            auto test = [&](auto file, std::string text, std::string_view hint) {
                if (!writeDocumentFile(file, text) || !widgets.open(file)) return false;
                widgets.move(widgets.text.size());
                widgets.suggest();
                return widgets.hint() == hint;
            };
            if (!test(path.parent_path() / "sample.ui.json", R"({"type":"Slider","ste)", "Slider.step  float") ||
                !test(path.parent_path() / "sample.cpp", "runtime.ui().wid", "canvas.widget(screen, key)") ||
                !test(path.parent_path() / "sample.hpp", "item->getComponent<UI::Label>()->tex", "Label.text  string"))
                return fail("Typed widget hints failed");
        }
        auto source = root / "nested" / "Source.lua";
        if (auto result = writeDocumentFile(source, "\xef\xbb\xbfline\r\nтест тест"); !result) return result;
        if (auto result = writeDocumentFile(root / "build" / "Source.lua", "тест"); !result) return result;
        const auto license = root / "LICENSE";
        const auto assets = root / "assets";
        if (!AssetStages::supports(assets / "materials/test.mat", assets) ||
            AssetStages::supports(assets / "materials/sprites/test.mat", assets) ||
            AssetStages::supports(assets / "models/test.obj", assets))
            return fail("Asset editor file routing");
        const auto binary = root / "binary";
        if (auto result = writeDocumentFile(license, "license text"); !result) return result;
        if (auto result = writeDocumentFile(binary, std::string("тест") + char(0)); !result) return result;
        if (AssetOpening::resolve(root, license, false, false, false).kind != AssetOpening::Kind::Text)
            return fail("Extensionless text file did not open");
        if (AssetOpening::resolve(root, binary, false, false, false).kind != AssetOpening::Kind::Info)
            return fail("Binary file opened as text");
        ProjectSearch index;
        auto files = index.scan(root, "nested/source", false, {});
        if (files.hits.size()!=1 || files.hits.front().path != source) return fail("Project path search failed");
        auto found = index.scan(root, "тест", true, {});
        if (found.hits.size()!=2 || found.hits.front().offset!=5 || !found.hits.front().label.ends_with(":2"))
            return fail("Project content search failed");
        if (index.cachedBytes() == 0 || index.cachedBytes() > ProjectSearch::cacheLimit)
            return fail("Search cache size failed");
        if (auto result = writeDocumentFile(source, "modified"); !result) return result;
        if (index.scan(root, "modified", true, {}).hits.size() != 1)
            return fail("Search cache missed a rapid edit");
        std::error_code stampError;
        std::filesystem::last_write_time(source, std::filesystem::file_time_type::clock::now() +
            std::chrono::seconds(2),stampError);
        if (stampError || index.scan(root,"modified",true,{}).hits.size()!=1 ||
            !index.scan(root,"тест",true,{}).hits.empty()) return fail("Search cache not refreshed");
        const auto added = source.parent_path() / "New.lua";
        if (auto status = writeDocumentFile(added, "created after initial search"); !status) return status;
        const auto addedFiles = index.scan(root, "new.lua", false, {});
        if (addedFiles.hits.size() != 1 || addedFiles.hits.front().path != added)
            return fail("Search index missed a created file");
        const auto moved = source.parent_path() / "Renamed.lua";
        std::filesystem::rename(added, moved, stampError);
        if (stampError || !index.scan(root, "new.lua", false, {}).hits.empty() ||
            index.scan(root, "renamed.lua", false, {}).hits.size() != 1)
            return fail("Search index missed a rename");
        std::filesystem::remove(moved, stampError);
        if (stampError || !index.scan(root, "renamed.lua", false, {}).hits.empty())
            return fail("Search index retained a deleted file");
        std::stop_source cancelled;
        cancelled.request_stop();
        if (!index.scan(root,"modified",true,{},cancelled.get_token()).hits.empty())
            return fail("Cancelled search returned hits");
        ScriptInspector unsaved;
        unsaved.browse(source);
        unsaved.replaceAll("draft текст");
        auto buffer = index.scan(root,"текст",true,unsaved.drafts());
        if (buffer.hits.size()!=1) return fail("Draft search failed");
        unsaved.revealMatch(buffer.hits.front().offset,"текст");
        if (unsaved.document().selection()!="текст" || !unsaved.dirty()) return fail("Search lost draft");
        ProjectFinder finder(root);
        auto prepare = [](std::span<const ProjectChange>, ProjectChangeDirection) -> Status { return {}; };
        auto accept = [](std::span<const ProjectChange>, ProjectChangeDirection) {};
        auto drafts = [&] { return unsaved.drafts(); };
        std::vector<TextInput::Input> escape(1);
        escape.front().key.scancode = Alpha::Engine::Key::Escape;
        const std::vector<TextInput::Input> noEvents;
        for (int attempt = 0; attempt < 3; ++attempt) {
            finder.open(true, unsaved.drafts(), "текст");
            surface.begin(nullptr);
            finder.draw(surface, noEvents, nullptr, [](const auto&...) {}, prepare, accept, drafts);
            surface.begin(nullptr);
            finder.draw(surface, escape, nullptr, [](const auto&...) {}, prepare, accept, drafts);
            if (finder.active()) return fail("Project search did not close");
            bool collected = false;
            for (int frame = 0; frame < 1000 && !collected; ++frame) {
                collected = finder.collectCompleted();
                if (!collected) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (!collected) return fail("Closed project search retained its task");
        }
        finder.open(true, unsaved.drafts(), "текст");
        std::vector<TextInput::Input> events(1);
        events.front().key.scancode = Alpha::Engine::Key::Enter;
        bool opened = false;
        for (int frame = 0; frame < 1000 && finder.active(); ++frame) {
            surface.begin(nullptr);
            finder.draw(surface, events, nullptr, [&](const auto& hit, auto query, SearchOptions) {
                opened = hit.path == source && hit.offset == 6 && query == "текст";
            }, prepare, accept, drafts);
            events.clear();
            if (finder.active()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!opened) return fail("Asynchronous project search failed");
        if (auto status = checkProjectReplace(root / "replace"); !status) return status;
        CodeDocument wide;
        wide.replace("abc\n\tтест");
        if (wide.maxColumns()!=8) return fail("Horizontal text width failed");
        wide.undo();
        if (wide.maxColumns()!=0) return fail("Horizontal width after undo failed");
        ScrollBar bar;
        int left = 0;
        surface.begin(nullptr);
        surface.gestures.columns = 5;
        bar.horizontal(surface, {0,0,180,100}, 20, 100, left);
        if (left!=5) return fail("Horizontal wheel failed");
        surface.mouse = {.x=179,.y=95,.pressed=true,.inside=true};
        bar.horizontal(surface, {0,0,180,100},20,100,left);
        if (left!=80) return fail("Horizontal scrollbar failed");
        ScrollBar vertical;
        int first = 0;
        auto scroll = [&] {
            vertical.vertical(surface, {0, 0, 190, 100}, 20, 100, first);
            bar.horizontal(surface, {0, 0, 180, 110}, 20, 100, left);
        };
        surface.begin(nullptr);
        surface.mouse = {.x=185, .y=8, .down=true, .pressed=true, .inside=true};
        scroll();
        surface.mouse.pressed = false;
        surface.mouse.y = 88;
        scroll();
        if (first != 80 || left != 80) return fail("Vertical drag changed the wrong axis");
        surface.mouse.down = false;
        surface.mouse.y = 10;
        scroll();
        if (first != 80) return fail("Vertical drag continued after release");
        surface.mouse.pressed = true;
        scroll();
        if (first != 0) return fail("Vertical track click failed");
        first = 80;
        vertical.vertical(surface, {0, 0, 190, 100}, 20, 12, first);
        if (first != 0) return fail("Short list retained scroll offset");
        surface.begin(nullptr);
        if (codeHelp(cppSource.hint()).empty()) return fail("Missing runtime help");
        cppSource.move(0);
        cppSource.move(cppSource.text.size(),true);
        cppSource.replace("void render(Alpha::Engine::Runtime& game) { game.dr");
        cppSource.suggest();
        if (cppSource.hint() != "runtime.draw()") return fail("Missing runtime alias completion");
        cppSource.accept();
        if (!cppSource.text.ends_with("game.draw") || codeHelp(cppSource.hint()).empty())
            return fail("Incorrect runtime alias insertion");
        using Menu = ContextMenu<EditorCommand>;
        Menu popup;
        std::array items{Menu::Item{"Copy", "Ctrl+C", EditorCommand::Copy, false},
                         Menu::Item{"Paste", "Ctrl+V", EditorCommand::Paste}};
        popup.open(30, 40);
        popup.key(MenuKey::Down, items);
        if (popup.key(MenuKey::Accept, items) != EditorCommand::Paste || popup.active())
            return fail("Invalid context menu selection");
        CodeDocument json;
        json.path = "test.json";
        json.replace("{\n  \"bad\": ]}");
        CodeDiagnostics fields;
        fields.update(json, true);
        if (fields.row() != 1) return fail("JSON diagnostic position failed");
        json.undo();
        json.replace("{}");
        fields.update(json, true);
        if (!fields.message().empty()) return fail("Stale JSON diagnostic");
        auto cpp = BuildLocation::parse("src/main.cpp:42:9: error: test");
        auto slang = BuildLocation::parse("src/light.slang(14,3): error 20");
        if (cpp.line != 42 || cpp.column != 9 || cpp.message != "error: test" ||
            slang.line != 14 || slang.column != 3 || slang.path != "src/light.slang")
            return fail("Compiler locations failed");
        return {};
    }
    Status checkWorkspace() {
        Document doc({});
        doc.catalog = w.document_.catalog;
        auto frame = [&] { return EditorFrame(doc, w.components_, w.script_, w.ui_, w.play_, w.runtime_, nullptr); };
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
        auto layout = readDocumentFile(EditorStyleSource::initial());
        if (!layout)
            return fail(layout.error());
        if (auto status = EditorStyle::checkFrame(*layout, initial); !status)
            return status;
        if (auto status = EditorStyle::checkRedraws(*layout, frame); !status) return status;
        if (EditorStyleSource::path().extension() != ".lua") {
            EditorStyle custom;
            auto preview = frame();
            PanelLayout panels;
            custom.refresh(w.script_.sources(), preview, w.modules_);
            if (!custom.update(1.f / 60, w.ui_, panels, preview))
                return fail("Cannot load project editor layout: " + custom.error);
        }
        auto sample = readDocumentFile(EditorStyleSource::examplePath());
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
            local pose=editor:componentAt(2)
            local shape=editor:componentAt(3)
            assert(editor:object().componentCount==3)
            assert(editor:component(pose).x==125)
            local renderer=editor:component(shape)
            local width=renderer.width
            editor:removeComponent(shape)
            assert(not editor:component(shape))
            renderer=editor:addComponent(shape)
            renderer.width=width
            assert(editor:component(shape).width==width)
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
            w.ui_.begin(nullptr);
            w.ui_.mouse = {.x = x, .y = y, .pressed = click, .inside = true};
            w.ui_.gestures = input;
            return w.drawFrame(nullptr);
        };
        if (auto status = gesture(0, 0, {}); !status)
            return status;
        const float cx = w.scene_.view.area.x + w.scene_.view.area.w * .5f, cy = w.scene_.view.area.y + w.scene_.view.area.h * .5f;
        auto& doc = w.document_;
        const auto count = doc.edit.scene().objects.size();
        const auto head = doc.history().head();
        if (auto status = gesture(cx, cy, {.pressX = cx, .pressY = cy, .pressed = RightButton, .held = RightButton}); !status)
            return status;
        if (w.contextOpen()) return fail("Scene menu opened before right release");
        if (auto status = gesture(cx, cy, {}); !status) return status;
        if (!w.hierarchyMenu_.active() || doc.edit.index != (spatial ? 1 : 0) ||
            w.scene_.view.world.camera().detached() || w.objects().dragging())
            return fail("Right click did not select the object without moving the camera");
        if (auto status = gesture(cx + 10, cy + 6 * 22 + 10, {}, true); !status) return status;
        if (w.contextOpen() || doc.edit.scene().objects.size() != count + 1)
            return fail("Scene menu duplicate failed");
        doc.undo();
        if (doc.history().head() != head || doc.edit.scene().objects.size() != count)
            return fail("Scene menu duplicate must undo in one step");
        const float x = cx - w.scene_.view.area.w * .3f, y = cy - w.scene_.view.area.h * .25f;
        if (auto status = gesture(x, y, {.pressX = x, .pressY = y, .pressed = RightButton}); !status) return status;
        if (!w.hierarchyMenu_.active() || doc.edit.object()) return fail("Scene background menu kept the object target");
        if (auto status = gesture(x + 8, y + 10, {}, true); !status) return status;
        const auto* created = doc.edit.object();
        if (!created || created->spatial() != spatial || (spatial ? created->x >= 0 || created->y <= 0 :
            std::abs(created->x - 64) > 4 || std::abs(created->y - 60) > 4))
            return fail("Scene menu lost the original click coordinates");
        w.selectGroup({spatial ? 1 : 0, doc.edit.index}, doc.edit.index);
        if (auto status = gesture(cx, cy, {.pressX = cx, .pressY = cy, .pressed = RightButton}); !status) return status;
        if (!w.contextOpen() || doc.edit.selection().size() != 2)
            return fail("Scene context lost multi-selection");
        if (auto status = gesture(10, 105, {}, true); !status) return status;
        if (w.contextOpen() || doc.edit.selection().size() != 2)
            return fail("Dismissal click reached the hierarchy behind the menu");
        doc.undo();
        if (doc.history().head() != head || doc.edit.scene().objects.size() != count || doc.edit.object())
            return fail("Scene placement was not a single undoable change");
        if (auto status = gesture(cx, cy, {.wheel = 3, .wheelX = cx, .wheelY = cy}); !status)
            return status;
        if (spatial) {
            if (auto status =
                    gesture(cx - 60, cy + 32,
                            {.pressX = cx, .pressY = cy, .pressed = Editor::LeftButton, .alt = true}, true);
                !status)
                return status;
            if (w.document_.edit.index != -1)
                return fail("Orbit selected an object");
        } else if (w.scene_.view.canvasView.canvas.zoom <= 1)
            return fail("Canvas did not zoom");
        const float shift = std::min(80.f, w.scene_.view.area.w * .18f);
        if (auto status = gesture(cx + shift, cy, {.pressX = cx, .pressY = cy, .pressed = Editor::MiddleButton});
            !status)
            return status;
        if (auto status = gesture(cx + shift, cy, {}, true); !status)
            return status;
        if (w.document_.edit.index != (spatial ? 1 : 0) || w.document_.dirty)
            return fail("Picking after navigation failed");
        if (auto status = gesture(40, 105, {.twice = true}, true); !status)
            return status;
        if (spatial) {
            if (w.document_.edit.index != 0 || w.document_.edit.object()->z != 500)
                return fail("Navigation modified Main Camera");
        } else if (w.scene_.view.canvasView.canvas.x != 160 || w.scene_.view.canvasView.canvas.y != 120 || w.scene_.view.canvasView.canvas.zoom <= 1)
            return fail("Hierarchy focus failed");
        w.scene_.view.reset();
        w.select(-1);
        return w.frame();
    }

    Status checkProjectReplace(const std::filesystem::path& root) {
        const auto first = root / "src" / "One.lua", second = root / "src" / "nested" / "Two.lua";
        const auto excluded = root / "src" / "excluded" / "Three.lua";
        const std::string diskFirst = "\xef\xbb\xbfName: Тест\r\nName: Второй\r\nunchanged\n";
        const std::string diskSecond = "Name: Диск\n";
        if (auto status = writeDocumentFile(first, diskFirst); !status) return status;
        if (auto status = writeDocumentFile(second, diskSecond); !status) return status;
        if (auto status = writeDocumentFile(excluded, diskSecond); !status) return status;
        DocumentSession files;
        if (auto status = files.open(second, false); !status) return status;
        auto& draft = files.current();
        draft.move(0);
        draft.move(draft.text.size(), true);
        draft.replace("Name: Черновик\n");
        ProjectSearch search;
        const SearchOptions regex{.regex = true, .matchCase = false};
        auto names = search.scan(root, "^src/(?:nested/)?(?:one|two)\\.lua$", false, {}, {}, regex);
        if (!names.error.empty() || names.hits.size() != 2) return fail("Regex file search failed");
        auto invalid = search.scan(root, "(", true, {}, {}, regex);
        if (invalid.error.empty() || !invalid.hits.empty()) return fail("Invalid regex accepted");
        auto plan = [&] {
            return search.scan(root, "^name: (\\p{L}+)$", true, files.drafts(), {}, regex,
                               "src/**/*.lua", "**/excluded/**", "Value: $1");
        };
        auto preview = plan();
        if (!preview.error.empty()) return fail(preview.error);
        if (preview.changes.size() != 2 || preview.replacements != 3 || preview.hits[0].length != 14 ||
            readDocumentFile(first) != diskFirst || !draft.text.starts_with("Name:"))
            return fail("Replace preview changed or missed a file");
#ifndef _WIN32
        std::error_code error;
        std::filesystem::permissions(first, std::filesystem::perms::owner_exec,
                                     std::filesystem::perm_options::add, error);
        if (error) return fail(error.message());
#endif
        ProjectReplaceJob job;
        auto apply = [&](std::vector<ProjectChange>& changes, ProjectChangeDirection direction) -> Status {
            if (auto status = files.validateProjectChanges(changes, direction); !status) return status;
            const auto* plan = changes.data();
            job.start(root, std::move(changes), direction);
            for (int i = 0; i < 3000; ++i) {
                if (auto result = job.collect()) {
                    changes = std::move(result->changes);
                    if (changes.data() != plan) return fail("Replacement copied its plan");
                    if (result->status) files.acceptProjectChanges(changes, direction);
                    return std::move(result->status);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return fail("Background replacement did not finish");
        };
        if (auto status = apply(preview.changes, ProjectChangeDirection::Replace); !status) return status;
        if (readDocumentFile(first) != "\xef\xbb\xbfValue: Тест\r\nValue: Второй\r\nunchanged\n" ||
            readDocumentFile(second) != diskSecond || readDocumentFile(excluded) != diskSecond ||
            draft.text != "Value: Черновик\n")
            return fail("Project replacement lost a draft, file filter or line endings");
#ifndef _WIN32
        if ((std::filesystem::status(first, error).permissions() & std::filesystem::perms::owner_exec) ==
                std::filesystem::perms::none || error)
            return fail("Replacement removed the executable bit");
#endif
        if (auto status = apply(preview.changes, ProjectChangeDirection::Undo); !status) return status;
        auto stale = plan();
        if (auto status = writeDocumentFile(first, "External\n"); !status) return status;
        if (apply(stale.changes, ProjectChangeDirection::Replace) || readDocumentFile(first) != "External\n" ||
            draft.text != "Name: Черновик\n")
            return fail("Replacing stale results changed files");

        struct Cancellation {
            std::stop_source stop;
            bool rolledBack{};
        } cancel;
        const ProjectChange changes[]{{first, "External\n", "First"}, {second, diskSecond, "Second"}};
        auto progress = [](void* context, ProjectChangePhase phase, std::size_t done, std::size_t) {
            auto& test = *static_cast<Cancellation*>(context);
            if (phase == ProjectChangePhase::Write && done == 1) test.stop.request_stop();
            if (phase == ProjectChangePhase::Rollback && done == 1) test.rolledBack = true;
        };
        if (ProjectChanges::commit(root, changes, ProjectChangeDirection::Replace, cancel.stop.get_token(),
                                   progress, &cancel) ||
            !cancel.rolledBack || readDocumentFile(first) != "External\n" || readDocumentFile(second) != diskSecond)
            return fail("Cancelled replacement failed to roll back written files");

        auto zero = SearchPattern::compile("(?=.)", regex);
        if (!zero) return fail(zero.error());
        std::vector<std::size_t> offsets;
        if (auto status = zero->scan("яa", [&](SearchSpan span, auto) {
                offsets.push_back(span.begin);
                return true;
            }); !status) return status;
        if (offsets != std::vector<std::size_t>{0, 2}) return fail("Zero-length match lost a UTF-8 boundary");
        auto cap = root / "many.txt";
        std::string many;
        for (int i = 0; i < 2200; ++i) many += "token ";
        if (auto status = writeDocumentFile(cap, many); !status) return status;
        auto all = search.scan(root, "token", true, {}, {}, {}, "*.txt", {}, "value");
        if (!all.error.empty() || all.changes.size() != 1 || all.replacements != 2200)
            return fail("Replace All stopped at the search-result limit");
        return {};
    }

    Status checkScenes() {
        if (auto result = w.document_.load(); !result)
            return result;
        auto& edit = w.document_.edit;
        auto originalWidth = edit.scene().canvasWidth;
        w.inspector_.activeKey = "Canvas W";
        w.inspector_.draft.clear();
        w.commit();
        if (w.error_ || !w.inspector_.activeKey.empty() || edit.scene().canvasWidth != originalWidth)
            return fail("Empty canvas edit changed the scene");
        for (unsigned i = 0; i < edit.data.scenes.size(); ++i) {
            edit.page = int(i);
            if (auto result = w.play_.play(w.runtime_, edit.data, edit.page); !result)
                return result;
            w.play_.view({0, 0, 1280, 800});
            FrameProfiler profile;
            profile.record(true);
            for (int step = 0; step < 6; ++step) {
                auto frame = profile.frame(w.runtime_);
                w.play_.paused = step == 3 || step == 4;
                w.play_.step = step == 4;
                if (auto result = w.play_.tick(w.runtime_); !result)
                    return result;
            }
            if (auto result = w.play_.stop(w.runtime_); !result)
                return result;
            if (profile.history().count != 6 || profile.latest().samples().empty())
                return fail("Play module did not contribute frame samples");
        }
        return {};
    }

    Status checkTransformFields() {
        Document doc({});
        doc.edit.scene().objects = {
            {.name="Rect", .parts="Rectangle", .x=15, .y=31, .width=64, .height=20, .color="#ffffff", .rz=-13, .id=1},
            {.name="Other", .parts="Rectangle", .x=27, .y=31, .width=64, .height=20, .color="#ffffff", .id=2}
        };
        doc.edit.select({0}, 0);
        InspectorController panel(w.ui_, w.play_, w.components_, w.panels_);
        ObjectInspector inspector{w.ui_, panel, w.components_, 20, 210};
        for (bool stage : {false, true}) {
            w.ui_.begin(nullptr);
            w.ui_.height = 720;
            inspector.draw(doc, nullptr, true, stage, false, [](auto&&...) {}, [](ComponentSection) {});
            if (auto status = w.ui_.finish(); !status) return status;
            const int lastButton = stage ? ObjectInspector::actionsY + 25 : ObjectInspector::originY + 24;
            const auto edge = w.ui_.pixels({13, lastButton + 4, 224, 1});
            bool frame{}, required{};
            w.runtime_.each<UI::RectTransform, UI::Image, UI::Text>(
                [&](const auto& rect, const auto& image, const auto& text) {
                    if (!rect.visible) return;
                    if (rect.y == edge.y && rect.x == edge.x && rect.width == edge.w && rect.height == edge.h &&
                        image.color == ((w.ui_.color(Palette::focus) << 8) | 255)) frame = true;
                    if (text.text == "Required" && rect.y >= edge.y && rect.y < edge.y + 24) required = true;
                });
            if (!frame || !required) return fail("Missing component frame or required transform at the object boundary");
        }
        const auto press = [&](int x, int y) {
            panel.cancel();
            w.ui_.begin(nullptr);
            w.ui_.mouse = {.x=float(x), .y=float(y), .pressed=true, .inside=true};
        };
        const auto layout = ObjectInspector::layout(*doc.edit.object(), true, false);
        const int position = layout.axes2D() + 31;
        const int rotation = position + TransformGrid<2>::pitch;
        const int size = rotation + TransformGrid<2>::pitch;
        for (int width : {210, 331}) {
            const auto check = [&](int x, int y, std::string_view key, std::string_view value) {
                press(x, y);
                panel.transform(doc, 20, width, layout, *doc.edit.object(), nullptr, true);
                return panel.activeKey == key && panel.draft == value;
            };
            const int x = 110, y = 20 + width - 18;
            if (!check(x, position, "X", "15") || !check(y, position, "Y", "31") ||
                !check(x, rotation, "Rot Z", "-13") || !check(y, rotation, "Rot Z", "-13") ||
                !check(x, size, "Width", "64") || !check(y, size, "Height", "20"))
                return fail("Transform2D axes, angle or size hit targets");
        }
        doc.edit.select({0, 1}, 0);
        const auto group = [&](int x) {
            press(x, 249);
            return panel.group(doc, 20, 300, true, false, [] {}, [] {});
        };
        if (!group(110) || panel.activeKey != "X" || !panel.draft.empty() ||
            !group(280) || panel.activeKey != "Y" || panel.draft != "31")
            return fail("Mixed and common Transform2D coordinates");
        doc.edit.select({0}, 0);
        doc.edit.object()->selectRenderer("");
        press(110, size);
        panel.transform(doc, 20, 300, layout, *doc.edit.object(), nullptr, true);
        if (!panel.activeKey.empty()) return fail("Empty 2D object has a size field");
        w.ui_.begin(nullptr);
        return {};
    }

    Status checkInspectorEdits() {
        const PlayApi catalog{.validate = [](const PlayApi::Component& component) -> Status {
            const auto value = component.fields.front().value;
            return value >= 0 && value <= 2 && std::trunc(value) == value ? Status{} : fail("Invalid mode");
        }};
        Document doc({});
        doc.catalog = &catalog;
        doc.edit.scene().objects = {
            {.name = "Parent", .parts = "Rectangle", .x = 24, .width = 10, .height = 10, .color = "#ffffff",
             .components = {{"CameraFollower", {{"mode", 2}}}}, .id = 1},
            {.name = "Child", .parts = "Rectangle", .x = 48, .width = 10, .height = 10, .color = "#ffffff",
             .id = 2, .parent = 1},
            {.name = "Leaf", .parts = "Rectangle", .x = 72, .width = 10, .height = 10, .color = "#ffffff",
             .id = 3, .parent = 2},
        };
        doc.edit.index = 0;
        const auto mode = InspectorField::component("CameraFollower", "mode");
        const auto original = doc.history().head();
        if (InspectorEdit::apply(doc, mode, 3.) || doc.history().head() != original ||
            doc.edit.object()->components.front().fields.front().value != 2.)
            return fail("Invalid inspector choice changed the document");
        if (auto choice = InspectorEdit::apply(doc, mode, 1.); !choice || !*choice)
            return fail("Valid inspector choice failed");
        const auto chosen = doc.history().head();
        InspectorNumberDrag drag;
        auto start = [&] {
            drag.begin(doc, {.x = 10, .y = 20, .down = true}, {0, 0, 150, 24},
                       InspectorField::positionX(), "24", 24, InspectorNumber::integer());
        };
        auto move = [&](float x, bool down = true) {
            return drag.update(doc, {.x = x, .y = 20, .down = down, .released = !down}, 1., [](auto&&...) {});
        };
        auto matches = [&](int x) {
            const auto& objects = doc.edit.scene().objects;
            return objects[0].x == x && objects[1].x == x + 24 && objects[2].x == x + 48;
        };
        start();
        if (!move(50) || !move(90) || !matches(44) || doc.history().head() != chosen)
            return fail("Inspector preview or descendant movement failed");
        drag.cancel(doc);
        if (!matches(24) || doc.history().head() != chosen)
            return fail("Inspector cancel changed the saved state or history");
        start();
        if (!move(50) || !move(10, false) || doc.history().head() != chosen || !matches(24))
            return fail("Returning to the start made an inspector edit");
        start();
        if (!move(50) || !move(90, false) || doc.history().head() == chosen || !matches(44))
            return fail("Inspector commit failed");
        doc.undo();
        if (!matches(24) || doc.history().head() != chosen)
            return fail("Inspector drag requires more than one Undo");
        doc.undo(true);
        if (!matches(44))
            return fail("Inspector drag redo lost descendants");
        return {};
    }

    Status checkGroupSelection() {
        Document doc({});
        auto& scene = doc.edit.scene();
        scene.objects = {
            {.name = "Parent", .parts = "Rectangle", .x = 10, .width = 10, .height = 10, .color = "#ffffff",
             .id = 10},
            {.name = "Child", .parts = "Rectangle", .x = 20, .width = 10, .height = 10, .color = "#ffffff",
             .id = 11, .parent = 10},
            {.name = "Other", .parts = "Rectangle", .x = 60, .width = 10, .height = 10, .color = "#ffffff",
             .id = 12},
        };
        doc.edit.select({0, 2}, 2, 0);
        doc.store("Initial group test");
        const auto initialWidth = scene.canvasWidth;
        auto resized = InspectorEdit::apply(doc, InspectorField::canvasWidth(), initialWidth + 1);
        if (!resized || !*resized || scene.canvasWidth != initialWidth + 1 || doc.edit.index != 2)
            return fail("Scene field edit changed the active object");
        doc.undo();
        if (doc.edit.scene().canvasWidth != initialWidth || doc.edit.selection() != std::vector<int>{0, 2})
            return fail("Scene field Undo lost the selection or canvas");
        auto changed = InspectorEdit::apply(doc, InspectorField::positionX(), 42.);
        if (!changed || !*changed || doc.edit.scene().objects[0].x != 42 || doc.edit.scene().objects[1].x != 52 ||
            doc.edit.scene().objects[2].x != 42)
            return fail("Group inspector edit did not update selected objects and hierarchy");
        doc.undo();
        auto& current = doc.edit.scene();
        if (current.objects[0].x != 10 || current.objects[1].x != 20 || current.objects[2].x != 60)
            return fail("Group inspector edit was not atomic in Undo");
        SceneEdits edits{doc};
        auto copy = edits.duplicate();
        if (!copy || *copy != 5 || doc.edit.selection() != std::vector<int>{3, 5} ||
            current.objects[4].parent != current.objects[3].id)
            return fail("Group duplicate lost selection or hierarchy");
        auto moved = edits.reparent(doc.edit.selection(), 0);
        if (!moved || !*moved || current.objects[3].parent != current.objects[0].id ||
            current.objects[5].parent != current.objects[0].id || current.objects[4].parent != current.objects[3].id)
            return fail("Group reparent changed internal hierarchy");
        auto unchanged = edits.reparent(doc.edit.selection(), 0);
        if (!unchanged || *unchanged)
            return fail("No-op group reparent created an edit");
        if (!edits.eraseObject() || doc.edit.index != -1 || current.objects.size() != 4 ||
            current.objects[3].parent != current.objects[0].id)
            return fail("Group delete damaged unselected descendants");

        Document cameras({});
        auto& spatial = cameras.edit.scene();
        spatial.objects = {
            {.name = "Camera A", .parts = "Camera", .width = 60, .height = 100, .color = "#ffffff", .id = 20},
            {.name = "Camera B", .parts = "Camera", .width = 48, .height = 100, .color = "#ffffff",
             .components = {{"Camera3D", {{"verticalFov", 72}}}}, .id = 21},
            {.name = "Mounted", .parts = "Cube", .width = 450, .height = 100, .color = "#ffffff",
             .components = {{"Camera3D", {{"priority", 4}}}}, .id = 22},
        };
        cameras.edit.select({0, 1, 2}, 1);
        SceneEdits cameraEdits{cameras};
        if (spatial.camera() != 2 || cameraEdits.eraseObject())
            return fail("Group delete removed every scene camera");
        if (!InspectorEdit::apply(cameras, InspectorField::fov(), 80.) ||
            !std::ranges::all_of(spatial.objects, [](const Object& item) { return item.cameraFov() == 80; }) ||
            spatial.objects[1].width != 48 || spatial.objects[2].width != 450 ||
            InspectorEdit::apply(cameras, InspectorField::fov(), 180.))
            return fail("FOV edit changed shape dimensions or ignored an explicit lens");
        cameras.undo();
        auto& lenses = cameras.edit.scene().objects;
        if (lenses[0].cameraFov() != 60 || lenses[1].cameraFov() != 72 || lenses[2].cameraField("verticalFov"))
            return fail("Camera undo lost the original lens fields");
        cameras.edit.select({0, 1}, 0);
        if (!cameraEdits.eraseObject() || lenses.size() != 1)
            return fail("Grouped cameras could not be replaced by a mounted lens");
        cameras.edit.select({0}, 0);
        if (cameraEdits.eraseObject())
            return fail("Group delete did not preserve the last camera rule");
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
        if (auto result = InspectorEdit::apply(doc, InspectorField::canvasWidth(), "1920"); !result) return fail(result.error());
        if (auto result = InspectorEdit::apply(doc, InspectorField::canvasHeight(), "1080"); !result) return fail(result.error());
        if (InspectorEdit::apply(doc, InspectorField::canvasHeight(), "0")) return fail("Accepted empty canvas");
        if (auto result = doc.save(); !result) return result;
        if (auto result = doc.load(); !result) return result;
        if (doc.edit.scene().canvasWidth != 1920 || doc.edit.scene().canvasHeight != 1080)
            return fail("Lost scene canvas");
        auto b = dir / "scenes/B.json";
        if (!doc.usesFile(b) || !doc.usesFile(index) || !doc.usesFile(dir / "scenes") || doc.usesFile(dir / "other.txt"))
            return fail("File tree did not protect scene references");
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
        if (doc.usesFile(b)) return fail("Detached scene is still locked");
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

    Status checkFileGestures(const std::filesystem::path& root) {
        namespace fs = std::filesystem;
        const auto folder = root / "Target";
        const auto external = root.parent_path() / "a.txt";
        if (auto status = writeDocumentFile(folder / "existing.txt", "keep"); !status) return status;
        if (auto status = writeDocumentFile(root / "a.txt", "first"); !status) return status;
        if (auto status = writeDocumentFile(root / "b.txt", "second"); !status) return status;
        if (auto status = writeDocumentFile(root / ".hidden", "hidden"); !status) return status;
        if (auto status = writeDocumentFile(external, "external"); !status) return status;
        FileTree tree(root);
        const auto game = root / "Game";
        ComponentHistory changes;
        Status result;
        std::string conversion;
        Vcs::FileAction revision{};
        auto& ui = w.ui_;
        auto frame = [&](int y, int button = 0, bool control = false, float x = 120.f) {
            tree.beginFrame();
            ui.begin(nullptr);
            ui.mouse = {.x = button == RightButton ? 110.f : x, .y = float(y), .down = button == LeftButton,
                        .pressed = button == LeftButton, .released = button == 0, .inside = true};
            ui.gestures.pressed = button;
            ui.gestures.control = control;
            ui.region({100, 100, 300, 400}, 0, 0, 300, 400, [&] {
                tree.draw(ui, 300, 50, nullptr, [](const auto&) { return false; },
                          [](const auto&) { return false; }, [](const auto&) {},
                          [&](Status status) { result = std::move(status); },
                          [](auto& model, FileMoves::Batch moves) { return FileMoves::apply(model, moves); },
                          [](const auto&) -> Status { return {}; }, [&](const auto& file, const auto& target) -> Status {
                              auto status = changes.begin(game, file, target, false,
                                  [](const auto&, auto) -> Status { return {}; });
                              if (status) changes.accept();
                              return status;
                          });
            });
            tree.drawMenu(ui, nullptr, [](const auto&) { return false; }, [](const auto&) { return false; },
                          [](const auto&) {}, [&](Status status) { result = std::move(status); },
                          [](auto& model, FileMoves::Batch moves) { return FileMoves::apply(model, moves); },
                          [&](const auto& paths, auto format) {
                              if (paths.size() == 1 && paths.front() == folder) conversion = format;
                          }, [&](const auto& paths, auto action) {
                              if (paths.size() == 1 && paths.front() == root / "a.txt") revision = action;
                          });
        };
        auto click = [&](int y, bool control = false) {
            frame(y, LeftButton, control);
            frame(y);
        };
        auto visibility = [&](int y, bool all) {
            frame(460, LeftButton, false, 200);
            if (!tree.filtering() || !tree.capturing()) return false;
            ui.mouse.y = float(y);
            tree.drawFilters(ui, nullptr);
            frame(460);
            const auto hidden = std::ranges::any_of(tree.model().rows(), [](const auto& row) {
                return row.name == ".hidden";
            });
            return !tree.filtering() && tree.model().all() == all && hidden == all;
        };
        if (!visibility(508, true) || !visibility(110, true) || !visibility(484, false))
            return fail("File visibility menu failed in a clipped project panel");
        tree.browseOnly(true);
        frame(160, RightButton);
        if (tree.capturing()) return fail("File context actions enabled in Play");
        frame(181, LeftButton);
        frame(160);
        if (!fs::exists(root / "a.txt")) return fail("File moved while browsing in Play");
        tree.browseOnly(false);
        frame(160, RightButton);
        constexpr int convertUI = 160 + 3 + 8 * 22 + 10;
        frame(convertUI);
        if (!conversion.empty() || !tree.menuActive()) return fail("Hover invoked conversion");
        frame(convertUI + 22, LeftButton, false, 360);
        if (conversion != "lua") return fail("Files UI conversion menu failed");
        frame(181, RightButton);
        constexpr int versionRow = 181 + 3 + 8 * 22 + 10;
        frame(versionRow);
        if (revision != Vcs::FileAction::None) return fail("Hover invoked a version command");
        frame(versionRow, LeftButton, false, 415);
        if (revision != Vcs::FileAction::Compare || tree.menuActive())
            return fail("Files VCS submenu clipped by the project panel");
        click(181);
        click(202, true);
        frame(181, LeftButton);
        frame(160);
        if (!result || fs::exists(root / "a.txt") || fs::exists(root / "b.txt") ||
            readDocumentFile(folder / "a.txt") != "first" || readDocumentFile(folder / "b.txt") != "second")
            return fail("Dragging a selection did not move both files");
        click(181);
        frame(181, RightButton);
        click(181 + 3 + 2 * 22 + 10);
        click(160);
        frame(230, RightButton);
        click(230 + 3 + 2 * 22 + 10);
        if (!result || readDocumentFile(root / "a.txt") != "first" || fs::exists(folder / "a.txt"))
            return fail("Cut and paste lost a file after collapsing its folder");
        if (auto status = tree.importFile(external, 120, 160); !status) return status;
        if (auto status = tree.importFile(external, 120, 160); !status) return status;
        if (readDocumentFile(external) != "external" || readDocumentFile(folder / "a.txt") != "external" ||
            readDocumentFile(folder / "a - Copy.txt") != "external" || readDocumentFile(root / "a.txt") != "first")
            return fail("External drop used the wrong folder or overwrote a file");
        frame(181, RightButton);
        click(181 + 3 + 5 * 22 + 10);
        if (!fs::exists(folder / "a - Copy.txt")) return fail("Deleted file before confirmation");
        click(195);
        if (!result || fs::exists(folder / "a - Copy.txt") || !fs::exists(folder / "a.txt"))
            return fail("Delete confirmation targeted the wrong file");
        frame(181, RightButton);
        click(181 + 3 + 6 * 22 + 10);
        if (!tree.naming()) return fail("Rename did not open");
        TextInput::Input renameEvents[]{{{}, "Renamed"}, {{Alpha::Engine::Key::Enter}, {}}};
        tree.input(renameEvents, nullptr, [&](Status status) { result = std::move(status); });
        frame(180);
        if (!result || tree.naming() || fs::exists(folder / "a.txt") ||
            readDocumentFile(folder / "Renamed.txt") != "external")
            return fail("Rename did not preserve the extension or contents");
        Creator creator(game);
        creator.choose(Creator::Component);
        if (auto status = creator.save(); !status) return status;
        tree = FileTree(game);
        click(160);
        click(181);
        frame(202, RightButton);
        click(202 + 3 + 6 * 22 + 10);
        if (!tree.naming()) return fail("Component rename did not open");
        tree.input(renameEvents, nullptr, [&](Status status) { result = std::move(status); });
        frame(180);
        const auto pair = creator.path().parent_path();
        if (!result || !fs::exists(pair / "Renamed.hpp") || !fs::exists(pair / "Renamed.cpp") ||
            fs::exists(creator.path()) || fs::exists(creator.implementation()))
            return fail("Files did not rename a component through its implementation");
        tree.refresh();
        frame(223, RightButton);
        click(223 + 3 + 5 * 22 + 10);
        if (!fs::exists(pair / "Renamed.cpp")) return fail("Component deleted before confirmation");
        click(195);
        if (!result || fs::exists(pair / "Renamed.hpp") || fs::exists(pair / "Renamed.cpp"))
            return fail("Files did not delete the component pair through its header");
        ui.begin(nullptr);
        return {};
    }

    static Status checkFileTreeModel(const std::filesystem::path& root) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::remove_all(root, ec);
        if (ec) return fail(ec.message());
        const auto sourceDir = root / "source", targetDir = root / "target";
        fs::create_directories(sourceDir, ec);
        if (ec) return fail(ec.message());
        fs::create_directories(targetDir, ec);
        if (ec) return fail(ec.message());
        const auto source = sourceDir / "Move.txt";
        if (auto status = writeDocumentFile(source, "move me"); !status) return status;
        ProjectTreeModel tree(root);
        std::filesystem::path renamed;
        if (tree.rename(source, "../outside", renamed) || tree.rename(source, "Child/File.txt", renamed))
            return fail("Invalid rename accepted");
        std::filesystem::path moved;
        if (auto status = tree.move(source, targetDir, moved); !status) return status;
        if (moved != targetDir / source.filename() || readDocumentFile(moved) != "move me")
            return fail("File tree move failed");
        std::filesystem::path copied;
        if (auto status = tree.copy(moved, targetDir, copied); !status) return status;
        if (copied == moved || readDocumentFile(moved) != "move me" || readDocumentFile(copied) != "move me")
            return fail("File tree copy failed");
        const auto conflictSource = sourceDir / "Conflict.txt";
        const auto conflictTarget = targetDir / "Conflict.txt";
        if (auto status = writeDocumentFile(conflictSource, "source"); !status) return status;
        if (auto status = writeDocumentFile(conflictTarget, "target"); !status) return status;
        if (tree.rename(sourceDir / "Conflict.txt", "../Conflict.txt", renamed) ||
            tree.rename(moved, "Conflict.txt", renamed)) return fail("Rename overwrote another file");
        if (tree.move(conflictSource, targetDir, moved) || !fs::exists(conflictSource) ||
            readDocumentFile(conflictTarget) != "target")
            return fail("File tree move overwrote an existing file");
        if (auto status = tree.remove(moved, false); !status) return status;
        if (fs::exists(moved)) return fail("File tree delete failed");
        if (auto status = tree.remove(copied, false); !status) return status;
        const auto folder = sourceDir / "Nested";
        fs::create_directories(folder, ec);
        if (ec) return fail(ec.message());
        if (auto status = writeDocumentFile(folder / "Child.txt", "nested"); !status) return status;
        const auto childFolder = folder / "ChildFolder";
        fs::create_directories(childFolder, ec);
        if (ec) return fail(ec.message());
        if (!tree.canMove(folder, targetDir) || tree.canMove(folder, childFolder) ||
            !tree.canCopy(folder, targetDir) || tree.canCopy(folder, childFolder))
            return fail("File tree folder move validation failed");
        std::filesystem::path copiedFolder;
        if (auto status = tree.copy(folder, targetDir, copiedFolder); !status) return status;
        if (readDocumentFile(copiedFolder / "Child.txt") != "nested" || !fs::exists(folder))
            return fail("File tree folder copy failed");
        if (tree.remove(copiedFolder, false) || !fs::exists(copiedFolder / "Child.txt"))
            return fail("File deletion recursively removed a replacement folder");
        if (tree.create(root.parent_path(), "outside.txt", false, copied))
            return fail("File tree allowed creation outside the project");
        if (auto status = tree.remove(copiedFolder, true); !status) return status;
        DocumentSession session;
        if (auto status = session.open(folder / "Child.txt", false); !status) return status;
        if (auto status = tree.move(folder, targetDir, moved); !status) return status;
        if (auto status = session.relocate(folder, moved); !status) return status;
        if (session.current().path != moved / "Child.txt")
            return fail("File tree move did not update an open document");
        if (readDocumentFile(moved / "Child.txt") != "nested")
            return fail("File tree folder move failed");
        if (auto status = tree.remove(moved, true); !status) return status;
        if (auto status = session.forget(moved); !status) return status;
        if (!session.current().path.empty())
            return fail("File tree delete retained an open document");
        if (fs::exists(moved)) return fail("File tree folder delete failed");
        return {};
    }

    static Status checkComponentCreation(const std::filesystem::path& root) {
        Creator creator(root);
        creator.choose(Creator::Component);
        const auto folder = root / "src/components";
        const auto header = folder / "NewComponent.hpp";
        const auto defaults = folder / "NewComponent.cpp";
        if (auto status = Creator::create(defaults, "existing"); !status) return status;
        if (creator.save() || std::filesystem::exists(header) || readDocumentFile(defaults) != "existing")
            return fail("Component creation ignored an existing implementation");
        creator.choose(Creator::Component);
        if (creator.name != "NewComponent2") return fail("Component naming ignored the implementation");
        if (auto status = creator.save(); !status) return status;
        auto declaration = readDocumentFile(folder / "NewComponent2.hpp");
        auto definition = readDocumentFile(folder / "NewComponent2.cpp");
        if (!declaration || !declaration->contains("int value{defaults.value};") ||
            !definition || !definition->starts_with("#include \"NewComponent2.hpp\"") ||
            !definition->contains("constinit const NewComponent2 NewComponent2::defaults") ||
            !definition->contains(".value = 0"))
            return fail("Missing generated component defaults");
        creator.choose(Creator::Component);
        if (auto status = Creator::create(creator.path(), "existing"); !status) return status;
        if (creator.save() || std::filesystem::exists(creator.implementation()) ||
            readDocumentFile(creator.path()) != "existing")
            return fail("Component creation ignored an existing header");
        return {};
    }

    static Status checkWidgetSave(const std::filesystem::path& path) {
        const std::string initial = "ui:mount(Canvas{Button{x=2,text=\"Test\"}})\n";
        if (auto result = Creator::create(path, initial); !result) return result;
        auto test = [&]() -> Status {
            ScriptInspector script;
            script.browse(path);
            if (!script.active) return fail(script.info);
            AssetStages stages;
            stages.open(std::make_unique<WidgetEditor>());
            auto& stage = stages.get<WidgetEditor>()->stage;
            Box view{0, 0, 320, 240};
            if (auto status = stage.open({0, {}, path, {}}, script.document(), view); !status) return status;
            script.hide();
            stage.bind([&](const auto& text) { script.replaceAll(text); });
            const std::string changed = "ui:mount(Canvas{Button{x=2,text=\"Replaced\"},Label{text=\"Extra\"}})\n";
            const ProjectChange changes[]{{path, initial, changed, true}};
            const auto size = stage.items().size();
            for (auto direction : {ProjectChangeDirection::Replace, ProjectChangeDirection::Undo}) {
                script.acceptProjectChanges(changes, direction);
                if (auto result = stages.reloadFiles(script.document(), [&](const auto& file) { return file == path; });
                    !result) return result;
                if (stage.items().size() != size + unsigned(direction == ProjectChangeDirection::Replace))
                    return fail("Visual stage missed a project edit");
            }
            WidgetSource source;
            source.load(initial, true, false);
            auto themed = source.patchTheme("Graphite");
            if (!themed || !stage.previewChange(*themed) || script.pending() ||
                !stage.previewChange(initial) || script.pending()) return fail("Preview changed document");
            source.load(*themed, true, false);
            if (auto result = stage.change(source.patch(1, {{"text", "Start"}, {"x", "15"}, {"style", "Slate"}})); !result)
                return result;
            if (!script.pending()) return fail("Missing visual draft");
            script.undo(false);
            if (script.document().text != initial || !stage.change(script.document().text, false))
                return fail("Visual undo");
            script.undo(true);
            if (!stage.change(script.document().text, false) || !script.saveAll())
                return fail("Visual redo/save");
            CodeDocument reloaded;
            if (!reloaded.open(path) || !reloaded.text.contains("x=15") || !reloaded.text.contains("Start") ||
                !reloaded.text.contains("Graphite") || !reloaded.text.contains("Slate") ||
                !stage.open({0, {}, path, {}}, reloaded, view))
                return fail("Visual save did not persist");
            return {};
        }();
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return test;
    }
    Status checkIsolation() {
        IsolateView camera;
        auto& ui = w.ui_;
        ui.begin(nullptr);
        const Box view{100, 50, 500, 300}, subject{115, 62, 100, 40}, bar{100, 355, 480, 23};
        camera.update(ui, view, subject, bar, false);
        auto fitted = camera.map(subject);
        if (fitted.w != 452 || fitted.x != 124 || fitted.y * 2 + fitted.h != 400) return fail("Isolate fit");
        ui.gestures.wheel = 2;
        ui.gestures.wheelX = 350;
        ui.gestures.wheelY = 200;
        camera.update(ui, view, subject, bar, false);
        if (camera.map(subject).w <= fitted.w) return fail("Isolate zoom");
        ui.gestures = {};
        ui.gestures.held = MiddleButton;
        ui.gestures.relativeX = 12;
        ui.mouse.inside = true;
        ui.mouse.x = 362;
        ui.mouse.y = 200;
        camera.update(ui, view, subject, bar, false);
        auto pointer = ui.mouse;
        camera.inverse(pointer);
        if (std::abs(pointer.x - 165) > .01f || std::abs(pointer.y - 82) > .01f) return fail("Isolate pointer");
        GameFrame frame;
        if (!frame.fill(subject.x, subject.y, subject.w, subject.h, 0xffffff)) return fail("Isolate command");
        frame.filterFrom(0, [&](auto& command) { return camera.project(frame, command); });
        auto result = frame.frame();
        if (result.count != 1 || result.commands[0].points[0].x != 100 || result.commands[0].points[2].x != 600)
            return fail("Isolate clipping");
        PanelStage panel;
        if (auto status = panel.open(R"({"row":{"sizeDelta":[0,24],"position":[0,0]}})"); !status)
            return status;
        PreviewContext context;
        context.descriptions.push_back({"row", "Label", ""});
        context("row", Box{110, 100, 100, 20}, 1);
        context("row", Box{110, 100, 100, 20}, 1);
        context("row", Box{110, 140, 100, 20}, 1);
        panel.select(1);
        panel.projectBounds(view, context, 0, 0, 1);
        if (panel.count() != 2 || panel.find(1)->components != "Label" || panel.find(1)->area.y != 50)
            return fail("Repeated UI regions");
        panel.step(1);
        panel.projectBounds(view, context, 0, 0, 1);
        if (panel.find(1)->area.y != 90) return fail("Repeated UI selection");
        ui.begin(nullptr);
        return {};
    }
    Status checkProjectPanel() {
        if (auto status = PreviewRegistryChecks::check(Editor::project.root); !status) return status;
        if (auto status = checkIsolation(); !status) return status;
        auto path = w.dialogue_.source();
        if (path.empty()) return {};
        // Exercise the path from Files, which can differ from the spelling
        // recorded by CMake in the game module.
        for (const auto& file : w.script_.files()) {
            std::error_code ec;
            if (std::filesystem::equivalent(file, path, ec)) {
                path = file;
                break;
            }
        }
        CodeDocument doc;
        if (auto status = doc.open(path); !status) return status;
        const Box view{208, 84, 960, 640};
        WidgetStage stage;
        if (auto status = stage.open({0, {}, path, {}}, doc, view); !status) return status;
        bool close = false, rendered = false, interactive = false;
        auto render = [&](int x, int y) -> Status {
            w.ui_.begin(nullptr);
            w.runtime_.draw().begin();
            w.ui_.mouse.x = x;
            w.ui_.mouse.y = y;
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            rendered = false;
            return stage.draw(w.ui_, w.runtime_.draw(), {200, 40, 976, 704}, view, .016f,
                [](auto) { return true; }, close,
                [&](const auto& file, const auto& source, Box area, Box bar, PreviewContext& context) {
                    interactive = context.interactive;
                    const auto before = w.runtime_.draw().frame().count;
                    bool result = w.dialogue_.stage(file, source, w.ui_, w.runtime_, area, bar, context);
                    rendered = result && w.runtime_.draw().frame().count > before &&
                               w.ui_.mouse.pressed && w.ui_.mouse.inside;
                    return result;
                });
        };
        if (auto result = render(600, 240); !result) return result;
        if (!rendered || interactive || close) return fail("Missing project UI in edit mode");
        auto full = w.runtime_.draw().frame().count;
        auto it = std::ranges::find_if(stage.items(), [](const auto& item) { return !item.visible.empty(); });
        if (it != stage.items().end()) {
            int ordinal = int(it - stage.items().begin());
            WidgetStage isolated;
            if (auto result = isolated.open({0, {}, path, {}}, doc, view, ordinal); !result) return result;
            w.ui_.begin(nullptr);
            w.runtime_.draw().begin();
            bool invoked = false;
            auto status = isolated.draw(
                w.ui_, w.runtime_.draw(), {200, 40, 976, 704}, view, .016f, [](auto) { return true; }, close,
                [&](const auto& file, const auto& source, Box area, Box bar, PreviewContext& context) {
                    return invoked = w.dialogue_.stage(file, source, w.ui_, w.runtime_, area, bar, context);
                });
            auto count = w.runtime_.draw().frame().count;
            if (!status || !invoked || count <= 2 || count > full)
                return fail("Isolated UI lost project drawing");
        }
        if (auto result = render(300, 54); !result) return result;
        if (!rendered || !interactive || close) return fail("Missing project UI in test mode");
        if (auto result = render(468, 54); !result) return result;
        if (rendered || close) return fail("Layout mode still runs project UI");
        w.ui_.begin(nullptr);
        w.runtime_.draw().begin();
        return {};
    }

    Status checkWidgetPreviews() {
        using Page = Authoring::CanvasPreview;
        Box view{0, 0, 320, 240};
        Page page;
        std::string code = R"(
            local n=ui:state(0)
            ui:mount(Canvas{
                Button{x=5,y=4,width=80,height=30,text="Test",onClick=function() n:set(n:get()+1) end},
                Label{x=5,y=55,width=80,height=30,text=ui:bind(n,function() return string.format("%d",n:get()) end)}
            })
        )";
        if (auto status = page.open(code, {}); !status) return status;
        if (auto status = page.prepare(view); !status) return status;
        auto* control = page.hit(8, 7);
        if (!control || !control->interactive || page.hit(130, 80)) return fail("UI widget picking");
        auto id = control->id;
        GameFrame frame;
        if (auto status = page.draw(frame, view, [](auto) { return false; }, id); !status) return status;
        const auto isolated = frame.frame().count;
        frame.begin();
        if (auto status = page.draw(frame, view, [](auto) { return false; }); !status) return status;
        if (!isolated || isolated >= frame.frame().count || page.hit(10, 60, id))
            return fail("UI widget isolation");
        if (auto status = page.test(view, {8, 7, true, true, false}, .016f); !status) return status;
        if (auto status = page.test(view, {120, 70, false, false, true}, .016f); !status) return status;
        if (page.clicked()) return fail("UI release outside button");
        if (auto status = page.test(view, {8, 7, true, true, false}, .016f); !status) return status;
        if (auto status = page.test(view, {8, 7, false, false, true}, .016f); !status) return status;
        if (page.clicked() != id || !page.hit(10, 60) || !page.hit(10, 60)->text.starts_with("1"))
            return fail("Lua click did not update the UI binding");
        {
            Page large;
            std::string source = R"({"type":"Canvas","children":[)";
            for (int i = 0; i < 1000; ++i) {
                if (i) source += ',';
                source += R"({"type":"Button","width":100,"height":24,"text":"Test"})";
            }
            source += "]}";
            if (auto result = large.openJson(source); !result) return result;
            if (auto result = large.prepare(view); !result) return result;
            frame.begin();
            if (auto result = large.draw(frame, view, [](auto) { return false; }); !result) return result;
            if (frame.frame().count <= 8192) return fail("Large UI preview truncated");
            frame.begin();
        }
        Page json;
        if (auto result = json.openJson(R"({"type":"Canvas","children":[{"type":"Button","x":3,"text":"Go"}]})");
            !result)
            return result;
        if (!json.prepare(view) || !json.hit(8, 7)) return fail("JSON widget picking");
        Scene scene{"Preview", {}};
        auto index = scene.append({"Menu", "Block", 50, 50, 10, 10, "#ffffff"});
        auto& owner = scene.objects[index];
        owner.components.emplace_back().type = "UI/Menu.lua";
        CodeDocument draft;
        draft.path = Editor::project.root / "src/ui/Menu.lua";
        draft.text = code;
        ScenePreview overlay;
        overlay.refresh(scene, draft, view, 0, -1);
        int selected = 0;
        if (!overlay.pick(view, 8, 7, [&](const auto& source) { selected = source.owner; }) ||
            selected != owner.id || !overlay.selected() || overlay.selected()->text != "Test")
            return fail("UI selection lost its scene component " + overlay.error);
        {
            auto saved = std::move(w.document_.edit);
            auto previous = std::move(w.scene_.preview);
            const bool components = w.componentView_;
            const bool preview = w.previewEnabled_;
            w.document_.edit = {};
            w.document_.edit.scene() = scene;
            w.document_.edit.scene().append({"Under button", "Block", 8, 7, 14, 14, "#ffffff"});
            w.scene_.preview = std::move(overlay);
            w.componentView_ = false;
            w.previewEnabled_ = true;
            w.runtime_.draw().begin();
            w.ui_.begin(nullptr);
            w.ui_.mouse.x = 220;
            w.ui_.mouse.y = 90;
            w.ui_.mouse.pressed = w.ui_.mouse.inside = true;
            if (auto status = w.viewport({200, 40, 344, 294}, true); !status) return status;
            if (!w.componentView_ || w.document_.edit.index != index || !w.scene_.preview.selected() ||
                w.scene_.preview.selected()->text != "Test")
                return fail("UI click reached the object underneath");
            w.inspector(nullptr);
            w.document_.edit = std::move(saved);
            w.scene_.preview = std::move(previous);
            w.componentView_ = components;
            w.previewEnabled_ = preview;
            w.scene_.view.reset();
            w.ui_.begin(nullptr);
        }
        Creator creator;
        creator.choose(Creator::Screen);
        for (unsigned i = 0; i < std::size(Creator::widgets); ++i) {
            creator.widget = i;
            Page sample;
            if (auto result = sample.open(creator.source(), {}); !result) return result;
            if (!sample.prepare(view) || !sample.hit(15, 15) ||
                !sample.hit(15, 15)->components.contains(Creator::widgets[i]))
                return fail("UI template not selectable");
        }
        auto checkStage = [&](const CodeDocument& doc) -> Status {
            WidgetStage stage;
            if (auto result = stage.open({0, {}, doc.path, {}}, doc, view); !result) return result;
            auto render = [&](int x, int y, bool context = false) -> Status {
                frame.begin();
                w.ui_.begin(nullptr);
                w.ui_.mouse.inside = true;
                w.ui_.mouse.pressed = !context;
                if (context) w.ui_.gestures.pressed = RightButton;
                w.ui_.mouse.x = x;
                w.ui_.mouse.y = y;
                bool close = false;
                stage.hierarchy(w.ui_, 200, 450);
                if (auto result = stage.draw(
                        w.ui_, frame, {200, 40, 360, 302}, {220, 80, 320, 240}, .016f,
                        [](const char*) { return false; }, close);
                    !result)
                    return result;
                if (close || frame.frame().count < 3) return fail("Empty widget stage");
                stage.inspector(w.ui_, 580, 220);
                return w.ui_.finish();
            };
            std::vector<std::string> edits;
            const auto initialCount = stage.items().size();
            stage.bind([&](const auto& updated) { edits.push_back(updated); });
            if (auto result = render(40, 80, true); !result) return result;
            if (!stage.menuActive()) return fail("Missing UI hierarchy menu");
            w.ui_.begin(nullptr);
            w.ui_.mouse = {.x = 60, .y = 80 + 2 * 22 + 10, .pressed = true, .inside = true};
            if (stage.drawMenu(w.ui_, nullptr) || stage.menuActive() || edits.size() != 1 ||
                stage.items().size() != initialCount + 1)
                return fail("UI menu root creation failed " + stage.field.error);
            if (!stage.change(doc.text, false)) return fail("UI menu edit did not replay");
            edits.clear();
            if (auto result = render(230, 89, true); !result) return result;
            if (!stage.menuActive() || !stage.cancel() || stage.menuActive() || !edits.empty())
                return fail("Widget menu cancellation edited the source");
            if (auto result = render(40, 430); !result) return result;
            if (edits.size() != 1) return fail("UI root creation failed " + stage.field.error);
            if (auto result = render(140, 405); !result) return result;
            if (edits.size() != 2) return fail("UI child creation failed " + stage.field.error);
            if (auto result = render(140, 430); !result) return result;
            if (edits.size() != 3 || stage.items().size() != initialCount + 1) return fail("UI deletion lost sibling data");
            if (!stage.change(doc.text, false) || !stage.change(edits[1], false) || edits.size() != 3)
                return fail("UI history replay published an edit");
            if (!stage.change(doc.text, false)) return fail("Failed to restore original layout");
            if (auto result = render(230, 89); !result) return result;
            if (auto result = render(300, 54); !result) return result;
            if (auto result = render(230, 89, true); !result) return result;
            if (stage.menuActive()) return fail("Widget editing menu is active in test mode");
            if (auto result = render(230, 89); !result) return result;
            return render(300, 54);
        };
        if (auto result = checkStage(draft); !result) return result;
        {
            WidgetStage stage;
            if (auto result = stage.open({0, {}, draft.path, {}}, draft, view); !result) return result;
            int writes = 0;
            std::string saved;
            stage.bind([&](auto& updated) {
                saved = updated;
                ++writes;
            });
            auto pointer = [&](int x, int y, bool down, bool pressed) -> Status {
                frame.begin();
                w.ui_.begin(nullptr);
                w.ui_.mouse.inside = true;
                w.ui_.mouse.pressed = pressed;
                w.ui_.mouse.down = down;
                w.ui_.mouse.released = !down;
                w.ui_.mouse.x = 220 + x;
                w.ui_.mouse.y = 80 + y;
                bool close = false;
                return stage.draw(
                    w.ui_, frame, {200, 40, 360, 302}, {220, 80, 320, 240}, .016f, [](auto) { return false; },
                    close);
            };
            if (!pointer(20, 15, true, true) || !pointer(26, 18, true, false) || writes ||
                !pointer(32, 20, false, false) || writes != 1 || !saved.contains("x=17,y=9") ||
                !saved.contains("onClick=function()"))
                return fail("UI move failed " + stage.field.error);
            if (!pointer(97, 39, true, true) || !pointer(107, 59, false, false) || writes != 2 ||
                !saved.contains("width=90,height=50"))
                return fail("UI resize failed " + stage.field.error);
            WidgetSource lua;
            lua.load(saved, true, false);
            if (!WidgetFields::text("normal", false) || !WidgetFields::flag("interactable", false))
                return fail("Missing reflected UI fields");
            if (lua.patch(2, {{"text", "bad"}})) return fail("Overwrote a Lua binding");
            auto caption = lua.patch(1, {{"text", "Hello"}});
            if (!caption || !stage.change(*caption) || !saved.contains("Hello")) return fail("UI label update");
            auto newButton = lua.add(0, "Button");
            if (!newButton || !stage.change(*newButton)) return fail("UI child insertion");
            if (!stage.change(lua.move(2, 1, true))) return fail("UI reorder");
            if (!stage.change(lua.remove(1))) return fail("UI removal");
        }
        draft.path = Editor::project.root / "src/ui/Menu.json";
        draft.text =
            R"({"type":"Canvas","children":[{"type":"Button","text":"OK","x":4},{"type":"Label","text":"Two","y":60}]})";
        scene.objects[index].components.front().type = "UI/Menu.json";
        ScenePreview attached;
        attached.refresh(scene, draft, view, 1, -1);
        if (!attached.pick(view, 8, 7, [](auto&) {}) || attached.selected()->text != "OK")
            return fail("JSON component preview " + attached.error);
        WidgetSource tree;
        tree.load(draft.text, false, false);
        auto nested = tree.move(2, 1, false, "");
        if (!nested) return fail(nested.error());
        tree.load(*nested, false, false);
        if (tree.move(1, 2, false, "") || tree.value(2, "text") != "Two") return fail("UI reparent");
        {
            WidgetSource panel;
            const std::string source =
                "{\"Box\":{\"position\":[\r\n  -2,\r\n  0.5\r\n],\"padding\":[\n\t1, 2,\n 3, 4\n],\"text\":\"[A B]\"}}";
            panel.load(source, false, true);
            const int id = panel.index("Box");
            if (panel.value(id, "position") != "[-2,0.5]" || panel.value(id, "padding") != "[1,2,3,4]" ||
                panel.value(id, "text") != "[A B]")
                return fail("Multiline UI arrays in inspector");
            auto changed = panel.patch(id, {{"position", "[3,4]"}});
            if (!changed || *changed != "{\"Box\":{\"position\":[3,4]" + source.substr(source.find(",\"padding\"")))
                return fail("UI array edit changed adjacent fields");
            panel.load(R"({"child":{"parent":"Box"},"$pixelScale":1,"Label":{},"Box":{},"end":{"parent":"child"}})", false, true);
            auto extra = panel.add(panel.index("Box"), "Label");
            if (!extra) return fail(extra.error());
            panel.load(*extra, false, true);
            if (panel.value(panel.index("Label2"), "parent") != "Box") return fail("Missing UI child");
            auto erased = panel.remove(panel.index("Box"));
            if (!erased || *erased != R"({"$pixelScale":1,"Label":{}})") return fail("Subtree deletion changed siblings");
            panel.load(*erased, false, true);
            if (panel.remove(0)) return fail("Removed the only layout root");
            auto added = panel.add(-1, "Button");
            UI::WidgetLayout layout;
            if (!added || !layout.load(*added) || !layout.contains("Button")) return fail("Invalid new UI root");
        }
        draft.path = Editor::project.root / "assets/ui/Example.ui.json";
        draft.text = R"({"Box":{"color":"#121212ff"},"Item":{"parent":"Box","text":"Stage"}})";
        if (auto result = checkStage(draft); !result) return result;
        w.ui_.begin(nullptr);
        return {};
    }

    Status check(const std::filesystem::path& file) {
        // The synthetic documents under build/ are not the user's workspace.
        // Keep normal project preparation protected, then isolate the fixtures
        // from the live checkout session. The VCS checks bind their own roots.
        Vcs::OfflineEdits::release();
        w.testing_ = true;
        w.ui_.requestedScale = 100;
        constexpr int playStop = -60, pause = 0, step = 60;
        auto click = [&](int x, int y) -> Status {
            auto window = w.runtime_.windows().main();
            auto* main = window ? &*window : nullptr;
            w.ui_.begin(main);
            w.ui_.mouse.x = x;
            w.ui_.mouse.y = y;
            w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
            if (!main && !w.inspector_.activeKey.empty())
                w.commit();
            if (auto result = w.drawFrame(main); !result)
                return result;
            if (w.error_)
                return fail(w.message_);
            return {};
        };
        auto clickToolbar = [&](int offset, bool expectedPlaying) -> Status {
            if (auto status = click(w.ui_.width / 2 + offset, 19); !status)
                return status;
            if (w.play_.playing() != expectedPlaying)
                return fail("Unexpected play state after toolbar click");
            return {};
        };
        auto clickView = [&](ViewportTabs::Tab tab) -> Status {
            const auto box = ViewportTabs::tab(w.docks_.native(DockSite::Scene), tab);
            if (auto s = click(box.x + box.w / 2, box.y + box.h / 2); !s) return s;
            if (w.tabs_.selected != tab || !w.play_.playing())
                return fail("Viewport tab did not preserve Play");
            return {};
        };
        auto livePointer = [&](float x, float y, bool press, bool release, bool alt = false) -> Status {
            w.ui_.begin(nullptr);
            w.ui_.mouse = {.x = x, .y = y, .down = !release, .pressed = press,
                           .released = release, .inside = true};
            w.ui_.gestures = {.pressX = x, .pressY = y, .pressed = std::uint8_t(press ? LeftButton : 0),
                              .held = std::uint8_t(release ? 0 : LeftButton), .alt = alt};
            return w.drawFrame(nullptr);
        };
        w.ui_.begin(nullptr);
        if (auto status = checkBuildCleanup(file.parent_path() / "hierarchy/cleanup"); !status) return status;
        if (auto status = checkBuildSelection(file.parent_path() / "hierarchy/build-selection"); !status) return status;
        if (auto status = checkBuildOperations(file.parent_path() / "hierarchy/build-operations"); !status) return status;
        if (auto status = checkBuildConfirmation(w.ui_); !status) return status;
        if (auto status = checkThemes(w.ui_, file.parent_path() / "hierarchy/settings/theme"); !status) return status;
        if (auto status = checkConsoleFilters(w.ui_); !status) return status;
        if (auto status = checkSceneToolbar(w.ui_); !status) return status;
        if (auto status = checkInspectorUnits(w.ui_); !status) return status;
        if (auto status = checkNetworkInspector(w.ui_, file.parent_path() / "hierarchy/network"); !status) return status;
        if (auto status = checkObjectReferences(w.ui_, file.parent_path() / "hierarchy/objects"); !status) return status;
        if (auto status = checkComponentGroups(w.ui_, file.parent_path() / "hierarchy/groups"); !status) return status;
        if (auto status = checkMegaDriveInspector(w.ui_, file.parent_path() / "hierarchy/megadrive"); !status) return status;
        if (auto status = checkEditorExtensions(w.ui_); !status) return status;
        if (auto status = checkWorkspaceMenu(w.ui_); !status) return status;
        if (auto status = checkDropdown(w.ui_); !status) return status;
        if (auto status = checkShaderCanvas(w.ui_); !status) return status;
        const int editMenu = w.ui_.width >= 900 ? 184 : 70;
        if (auto status = click(editMenu, 19); !status) return status;
        if (!w.menu_.active()) return fail("Edit menu did not open");
        if (auto status = click(editMenu, 132); !status) return status;
        if (w.menu_.active() || !w.history_.open) return fail("History consumed the menu click");
        if (auto status = w.frame(); !status) return status;
        if (!w.history_.open) return fail("History closed on release");
        if (auto status = click(5, 55); !status) return status;
        if (w.history_.open) return fail("History ignored a new outside click");
        if (auto status = checkPlatforms(file.parent_path() / "hierarchy/platforms"); !status) return status;
        if (auto status = checkReleasePanel(w.ui_, file.parent_path() / "hierarchy/releases"); !status) return status;
        if (auto status = checkInputActions(w.ui_, file.parent_path() / "hierarchy/input"); !status) return status;
        if (auto status = checkPlatformPanel(file.parent_path() / "hierarchy/panel"); !status) return status;
        if (auto status = checkPlatformModes(w.ui_, file.parent_path() / "hierarchy/platform-modes"); !status) return status;
        for (auto [key, operation] : {std::pair{"Clean", BuildOperation::Clean},
                                      std::pair{"Rebuild", BuildOperation::Rebuild},
                                      std::pair{"ResetCMake", BuildOperation::Reconfigure}}) {
            w.action(key);
            auto& pending = w.builds_.pending_;
            if (!pending || pending->operation != operation || pending->jobs.empty())
                return fail("Missing confirmation for selected builds");
            pending->jobs = {{.id = "test", .directory = "build/test"}};
            w.menu_.beginFrame();
            if (auto status = click(editMenu, 19); !status) return status;
            if (!w.menu_.visible() || w.menu_.active() || !w.builds_.confirming())
                return fail("Build confirmation must keep the workspace visible and block background clicks");
            if (auto status = click(870,463); !status) return status;
            if (w.builds_.active() || w.build_.running() || w.cleanupOnExit_) return fail("Cancel changed builds");
        }
        w.action("Platforms");
        if (!w.builds_.platforms()) return fail("Platform menu missing");
        if (auto status = click(410,24); !status) return status;
        if (auto status = click(1210,24); !status) return status;
        if (w.builds_.active()) return fail("Platform menu did not close");
        w.ui_.begin(nullptr);
        if (auto status = checkFileTreeModel(file.parent_path() / "hierarchy" / "file-tree"); !status)
            return status;
        if (auto status = checkSplineEditing(w.ui_,file.parent_path() / "hierarchy/spline"); !status) return status;
        if (auto status = checkComponentCreation(file.parent_path() / "hierarchy/components"); !status)
            return status;
        if (auto status = checkCodeHints(); !status) return status;
        if (auto status = checkCodeUndo(); !status) return status;
        if (auto status = checkCodeLayout(); !status) return status;
        if (auto status = checkCodeHighlight(); !status) return status;
        if (auto status = checkLinkedSave(file.parent_path() / "hierarchy"); !status) return status;
        if (auto status = checkPlaySources(file.parent_path() / "hierarchy/play-sources"); !status) return status;
        if (auto status = checkCodeCall(); !status) return status;
        if (auto status = checkIncludeDirective(); !status) return status;
        if (auto status = checkCodeNavigation(w.ui_, file.parent_path() / "hierarchy"); !status) return status;
        if (auto status = checkCodeInteractions(w.ui_); !status) return status;
        if (auto status = checkLspEdits(file.parent_path() / "hierarchy/lsp-edits"); !status)
            return status;
        if (auto status = ComponentFileChecks::check(file.parent_path() / "hierarchy/component-files"); !status)
            return status;
        if (auto status = checkFileGestures(file.parent_path() / "hierarchy" / "file-gestures"); !status)
            return status;
        if (auto status = checkTransformFields(); !status) return status;
        if (auto status = checkInspectorEdits(); !status)
            return status;
        if (auto status = checkGroupSelection(); !status)
            return status;
        if (auto status = checkSceneFiles(file.parent_path() / "hierarchy" / "merge"); !status)
            return status;
        if (auto status = checkSceneRollback(file.parent_path() / "hierarchy" / "rollback"); !status) return status;
        if (auto status = checkAssetReferences(file.parent_path() / "hierarchy" / "references"); !status) return status;
        if (auto status = checkAssetRegistry(file.parent_path() / "hierarchy" / "registry"); !status) return status;
        if (auto status = checkAssetRelinker(); !status) return status;
        if (auto status = checkDebugTools(w.ui_,w.runtime_,w.play_); !status) return status;
        if (auto status = checkSimulationDebugger(w.ui_,w.runtime_); !status) return status;
        if (auto status = checkDebugGameView(w.ui_,file.parent_path()); !status) return status;
        if (auto status = checkNativeDebugger(); !status) return status;
        if (auto status = checkEcsDebug(); !status) return status;
        if (auto status = checkFrameDebugger(w.ui_, w.runtime_); !status) return status;
        if (auto status = checkProfiler(w.runtime_); !status) return status;
        if (auto s = checkDockDrag(w.ui_); !s) return s;
        if (auto s = checkDockViewport(); !s) return s;
        if (auto s = checkWorkspaceDock(w.ui_, w.runtime_, file.parent_path() / "hierarchy"); !s) return s;
        if (auto status = checkProfilerDock(w.ui_, w.runtime_, file.parent_path() / "hierarchy/editor.dock", [&] {
                return EditorFrame(w.document_, w.components_, w.script_, w.ui_, w.play_, w.runtime_, nullptr);
            }); !status) return status;
        if (auto status = checkRetainedCode(w.document_, w.components_, w.play_, w.runtime_, w.modules_,
                                            file.parent_path() / "hierarchy"); !status) return status;
        if (auto status = checkMixedView(w.runtime_, w.ui_); !status) return status;
        if (auto status = checkHierarchyTree(w.ui_); !status) return status;
        if (auto status = checkSceneComposition(file.parent_path() / "hierarchy/composition"); !status) return status;
        if (auto status = checkAssetMoves(file.parent_path() / "hierarchy" / "moves"); !status) return status;
        if (auto status = checkSchemas(file.parent_path() / "hierarchy" / "schemas"); !status) return status;
        if (auto status = checkStudios(file.parent_path() / "hierarchy" / "studios", w.ui_, w.runtime_); !status)
            return status;
        if (auto status = checkCrossSymbols(file.parent_path() / "hierarchy" / "symbols"); !status) return status;
        if (auto status = checkAssetFingerprint(file.parent_path() / "hierarchy" / "fingerprints"); !status) return status;
        if (auto status = checkExternalAssets(file.parent_path() / "hierarchy" / "external"); !status) return status;
        if (auto status = checkLiveAssetMoves(file.parent_path() / "hierarchy" / "relocate"); !status) return status;
        if (auto status = checkHierarchy(file.parent_path() / "hierarchy" / "scenes.json"); !status)
            return status;
        if (auto result = checkWorkspace(); !result)
            return result;
        if (auto result = EditorStyle::check(); !result)
            return result;
        if (auto result = checkWidgetSave(file.parent_path() / "hierarchy" / "stage-save.lua"); !result)
            return result;
        if (auto result = checkWidgetGroups(); !result) return result;
        if (auto result = checkWidgetPreviews(); !result) return result;
        if (auto result = checkProjectPanel(); !result) return result;
        if (auto result = ScenePreview::check(); !result)
            return result;
        const auto* healthSource = w.components_.find("Health");
        if (!healthSource || healthSource->path.empty())
            return fail("Cannot locate Health source");
        const auto healthPath = std::filesystem::path(healthSource->path);
        if (auto status = PanelLayout::check(w.ui_); !status)
            return status;
        if (auto result = AssetDrop::check(file.parent_path() / "hierarchy" / "models"); !result)
            return result;
        if (auto s = checkOriginLinks(); !s) return s;
        if (auto s = checkOriginHistory(); !s) return s;
        if (auto s = checkNestedOrigins(file.parent_path() / "hierarchy/nested-origins"); !s) return s;
        if (auto s = checkOverridePanel(w.ui_, file.parent_path() / "hierarchy/override-panel"); !s) return s;
        if (auto s = checkPanelOwnership(w.ui_); !s) return s;
        if (auto result = checkTiles(); !result) return result;
        if (auto result = checkSelection(w.ui_); !result) return result;
        if (auto result = checkMaterialEditor(w.runtime_,w.ui_); !result) return result;
        if (auto result = SpriteEditor::check(file.parent_path() / "hierarchy" / "sprites"); !result)
            return result;
        {
            auto folder = file.parent_path() / "hierarchy";
            AssetPreview preview;
            for (auto fileName : {"models/sample.obj","models/sample.mtl"}) {
                if (auto result = preview.open(w.runtime_,folder / fileName,folder); !result) return result;
                for (int i = 0; i < 2; ++i) {
                    w.runtime_.draw().begin();
                    w.ui_.begin(nullptr);
                    if (auto result = preview.draw(w.runtime_,w.ui_,{10,20,360,300},w.tiles_); !result) return result;
                    if (w.runtime_.draw().frame().count < 2) return fail("Empty mesh preview");
                }
                preview.close();
                if (preview.active()) return fail("Cannot leave preview");
            }
            w.runtime_.draw().begin();
            w.ui_.begin(nullptr);
        }
        if (auto result = TransformTool::check(file.parent_path() / "hierarchy" / "transforms" / "scenes.json"); !result)
            return result;
        if (auto result = DialogueGraph::check(file.parent_path() / "hierarchy" / "graph", w.ui_); !result)
            return result;
        if (auto result = checkCodeTools(file); !result) return result;
        if (auto result = w.script_.check(file); !result)
            return result;
        if (auto result = w.frame(); !result)
            return result;
        w.addObject();
        auto attach = [&](const char* name) -> Status {
            if (!w.componentView_) {
                if (auto result = click(w.ui_.width - 77, 53); !result) return result;
            }
            if (auto result = click(w.ui_.width - 77, 166); !result) return result;
            w.inspector_.draft = name;
            return click(w.ui_.width - 95, 233);
        };
        if (auto result = attach("hEaLtH"); !result)
            return result;
        auto& added = w.document_.edit.object()->components;
        if (added.size() != 1 || added[0].type != "Health" || added[0].fields.size() != 1 ||
            added[0].fields[0].value != 100)
            return fail("Add Component failed");
        if (auto result = click(w.ui_.width - 119, 257); !result)
            return result;
        if (!w.script_.active || w.script_.document().path.filename() != healthPath.filename())
            return fail("Cannot open component source");
        w.script_.hide();
        w.script_.scripts = false;
        if (auto result = w.frame(); !result)
            return result;
        if (auto result = click(w.ui_.width - 64, 225); !result)
            return result;
        const auto previousRevision = w.document_.revision();
        w.inspector_.draft = "invalid";
        if (w.commit() || !w.inspector_.invalid() || w.inspector_.draft != "invalid" ||
            w.document_.revision() != previousRevision || !w.inspector_.reason().contains("number"))
            return fail("Invalid inspector input was lost or stored");
        w.inspector_.draft = "75";
        w.commit();
        if (w.error_)
            return fail(w.message_);
        if (auto result = click(w.ui_.width - 48, 197); !result)
            return result;
        if (!w.document_.edit.object()->components.empty())
            return fail("Remove Component failed");
        w.document_.undo();
        w.document_.undo(true);
        if (!w.document_.edit.object()->components.empty())
            return fail("Redo Component failed");
        w.document_.undo();
        if (auto result = w.document_.save(); !result)
            return result;
        if (auto result = w.document_.load(); !result)
            return result;
        if (w.document_.edit.scene().objects.size() != 1)
            return fail("Editor round trip failed");
        if (auto status = checkAttachments(); !status) return status;
        if (auto status = checkShortcuts(); !status)
            return status;
        if (auto status = checkNavigation(false); !status)
            return status;
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        struct Keys {
            Alpha::Engine::Key key;
            bool ctrl;
            bool isKeyPressed(Alpha::Engine::Key code) const { return key == code; }
            bool isKeyDown(Alpha::Engine::Key code) const { return ctrl && code == Alpha::Engine::Key::LeftCtrl; }
        } keys{Alpha::Engine::Key::Escape, false};
        w.keyboard(keys);
        if (!w.play_.playing()) return fail("Escape stopped Play");
        if (!w.showingPlay()) return fail("Play did not activate the game viewport");
        auto* block = w.play_.object(w.runtime_, 0);
        const auto health = w.document_.edit.scene().objects.front().components.front();
        auto hp = [&] { return w.document_.catalog->current(block, health, {"hp", -1}); };
        if (!block || hp() != 75)
            return fail("Component round trip failed");
        if (!w.document_.catalog->assign(block, health, {"hp", 7}) || hp() != 7)
            return fail("Cannot edit live component");
        w.select(0);
        if (auto s = w.inspector_.playEdits.captureFields(w.document_, block, health.type); !s) return s;
        if (!w.inspector_.playEdits.pending() || hp() != 7)
            return fail("Keep did not capture the simulated component");
        if (!w.document_.catalog->assign(block, health, {"hp", 18})) return fail("Cannot advance live value");
        w.action("Undo");
        if (w.inspector_.playEdits.pending() || hp() != 18)
            return fail("Undo of Keep changed gameplay");
        w.action("Redo");
        if (!w.inspector_.playEdits.pending() || hp() != 18 ||
            std::get<double>(w.inspector_.playEdits.changes().front().after) != 7)
            return fail("Redo of Keep lost the captured gameplay value");
        w.action("Undo");
        if (!w.document_.catalog->assign(block, health, {"hp", 7})) return fail("Cannot restore live value");
        auto checkHeld = [&](bool paused) -> Status {
            const auto frames = w.play_.frames;
            w.action("Files");
            w.browse(Editor::project.root / "src/Game.hpp");
            if (!w.files_.active || !w.script_.active) return fail("Source unavailable during Play");
            if (auto result = w.frame(); !result) return result;
            w.action("CloseFile");
            if (w.script_.active || w.play_.paused != paused || w.play_.frames != frames || hp() != 7)
                return fail("Play advanced or lost pause state while editing code");
            return {};
        };
        if (auto status = checkHeld(false); !status) return status;
        if (auto result = clickToolbar(pause, true); !result)
            return result;
        if (w.play_.frames != 1)
            return fail("Pause failed");
        if (auto status = checkHeld(true); !status) return status;
        if (auto result = clickToolbar(step, true); !result)
            return result;
        if (w.play_.frames != 2)
            return fail("Step failed");
        const auto beforeTabs = w.document_.revision();
        if (auto s = clickView(ViewportTabs::Scene); !s) return s;
        if (!w.scene_.view.readOnly || !w.play_.paused || w.play_.frames != 2)
            return fail("Scene tab lost Pause or unlocked the document");
        if (auto s = clickToolbar(step, true); !s) return s;
        if (!w.play_.paused || w.play_.frames != 3 || w.showingPlay())
            return fail("Step did not advance just one hidden game frame");
        if (auto s = clickToolbar(pause, true); !s) return s;
        if (auto s = clickView(ViewportTabs::Play); !s) return s;
        if (w.play_.paused || w.play_.frames != 5 || hp() != 7 || beforeTabs != w.document_.revision())
            return fail("Switching views restarted Play or wrote the scene");
        if (auto s = clickToolbar(pause, true); !s) return s;
        {
            auto& view = w.scene_.view;
            auto& edits = w.inspector_.playEdits;
            const auto saved = block->transform();
            block->transform().position.x = 83.25f;
            block->transform().position.y = 76.125f;
            const auto initial = block->transform();
            const float x = view.area.x + 83 * view.scale, y = view.area.y + 76 * view.scale;
            w.select(-1);
            if (auto s = livePointer(x, y, true, false, true); !s) return s;
            if (w.document_.edit.index != 0 || !w.showingPlay()) return fail("Alt click missed the live 2D object");
            w.select(-1);
            view.canvasView.canvas = {};
            if (auto s = clickView(ViewportTabs::Scene); !s) return s;
            block->setActive(false);
            if (auto s = livePointer(x, y, true, false); !s) return s;
            if (auto s = livePointer(x, y, false, true); !s) return s;
            if (w.document_.edit.index != -1) return fail("Inactive Play object remained pickable");
            block->setActive(true);
            if (auto s = livePointer(x, y, true, false); !s) return s;
            if (auto s = livePointer(x, y, false, true); !s) return s;
            if (w.document_.edit.index != 0) return fail("Scene picked source coordinates instead of live coordinates");
            view.transform.setMode(TransformTool::Mode::Move);
            if (!view.transform.gizmoEnabled()) view.transform.toggleGizmo();
            view.snap = false;
            w.play_.paused = false;
            if (auto s = livePointer(x, y, true, false); !s) return s;
            if (!w.play_.paused || !w.liveScene_.dragging()) return fail("Live drag did not pause the game");
            if (auto s = livePointer(x + 20, y, false, false); !s) return s;
            w.keyboard(keys);
            if (auto s = livePointer(x + 20, y, false, true); !s) return s;
            if (w.liveScene_.dragging() || !Levels::same(block->transform(), initial) || edits.pending())
                return fail("Escape committed a live drag");
            if (auto s = livePointer(x, y, true, false); !s) return s;
            if (auto s = livePointer(x + 40, y + 28, false, true); !s) return s;
            if (block->transform().position.x == initial.position.x || block->transform().position.y == initial.position.y ||
                !edits.pending() || w.document_.revision() != beforeTabs)
                return fail("Live drag did not exclusively change the running instance");
            w.action("Undo");
            if (!Levels::same(block->transform(), initial) || edits.pending() || edits.canUndo())
                return fail("Live drag cancellation lost precision or grouped unrelated changes");
            edits.clearHistory();
            block->transform() = saved;
            if (auto s = clickView(ViewportTabs::Play); !s) return s;
        }
        if (auto result = checkPlayEdits(*w.document_.catalog); !result) return result;
        w.select(0);
        w.componentView_ = true;
        if (auto result = click(w.ui_.width - 64, 225); !result) return result;
        if (w.inspector_.activeKey != "Health.hp") return fail("Play component input unavailable");
        w.inspector_.draft = "oops";
        if (w.commit() || hp() != 7 || !w.inspector_.invalid() || w.inspector_.playEdits.pending())
            return fail("Invalid Play input changed live state");
        w.keyboard(keys);
        if (!w.inspector_.activeKey.empty() || w.inspector_.invalid() || hp() != 7)
            return fail("Escape did not cancel invalid Play input");
        if (auto result = click(w.ui_.width - 64, 225); !result) return result;
        w.inspector_.draft = "53";
        w.commit();
        if (hp() != 53) return fail("Inspector did not write the live component");
        const auto pausedFrames = w.play_.frames;
        auto liveControl = [&](int right) {
            const auto area = w.docks_.native(DockSite::Scene);
            return click(area.x + area.w - right, area.y + 15);
        };
        if (auto s = liveControl(89); !s) return s;
        if (w.play_.speed() != .5f || !w.play_.paused || w.play_.frames != pausedFrames)
            return fail("Changing the Play rate advanced a paused simulation");
        if (auto s = liveControl(52); !s) return s;
        if (w.play_.speed() != 1.f) return fail("Clicking the Play rate did not reset it");
        keys = {Alpha::Engine::Key::Z, true};
        w.keyboard(keys);
        if (hp() != 7 || w.inspector_.playEdits.pending() || !w.inspector_.playEdits.canRedo())
            return fail("Ctrl+Z failed to restore the gameplay value independently of the document");
        keys = {Alpha::Engine::Key::Y, true};
        w.keyboard(keys);
        if (hp() != 53 || !w.inspector_.playEdits.pending())
            return fail("Ctrl+Y failed to restore the Play edit and Stop review");
        const bool wasActive = block->active();
        w.hierarchyAction(HierarchyAction::TogglePlayActive);
        if (block->active() == wasActive) return fail("Play activity did not toggle");
        if (auto s = liveControl(189); !s) return s;
        if (block->active() != wasActive || hp() != 53) return fail("Undo changed an unrelated live field");
        const auto prior = block->transform();
        block->transform().position.x = 83.25f;
        w.hierarchyAction(HierarchyAction::ResetPlayPose);
        if (block->transform().position.x != w.document_.edit.object()->placement().transform().position.x)
            return fail("Reset pose did not use the source object");
        w.action("Undo");
        if (block->transform().position.x != 83.25f) return fail("Undo lost precision after Reset pose");
        block->transform() = prior;
        std::weak_ptr<const PlayApi> retired;
        if (auto status = checkPlayReload(w.play_, w.runtime_, w.document_, w.catalog_, retired); !status)
            return status;
        if (hp() != 53 || (!w.catalog_->reloadKey.empty() && retired.expired()))
            return fail("Lost a live edit or released code during Play");
        const int rotation = w.document_.edit.object()->rz;
        w.applyField(InspectorField::rotationZ(), rotation == 12 ? 13 : 12);
        if (!w.document_.catalog->assign(block, health, {"hp", 9})) return fail("Cannot simulate gameplay");
        keys = {Alpha::Engine::Key::P, true};
        w.keyboard(keys);
        if (w.play_.playing()) return fail("Ctrl+P did not stop Play");
        if (w.inspector_.playEdits.canUndo() || w.inspector_.playEdits.canRedo() || w.play_.speed() != 1.f)
            return fail("Play history or speed leaked into edit mode");
        if (w.tabs_.selected != ViewportTabs::Scene) return fail("Stop left the Play tab active");
        if (!retired.expired()) return fail("Retained an unused Play module after Stop");
        auto storedHp = [&] { return w.document_.edit.scene().objects.front().components.front().fields.front().value; };
        if (w.inspector_.playEdits.changes().size() != 2 || storedHp() != 75)
            return fail("Stop automatically saved live values");
        const int top = (w.ui_.height - 506) / 2;
        if (auto result = click(w.ui_.width / 2, top + 104); !result) return result;
        if (auto result = click(w.ui_.width / 2 + 210, top + 482); !result) return result;
        if (w.inspector_.playEdits.pending() || storedHp() != 53 || w.document_.edit.scene().objects.front().rz != rotation)
            return fail("Cannot selectively apply Inspector changes after Stop");
        w.document_.undo();
        if (storedHp() != 75) return fail("Cannot undo applied Play changes");
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        if (!w.showingPlay() || w.play_.paused || w.play_.frames != 1)
            return fail("Restart failed");
        block = w.play_.object(w.runtime_, 0);
        if (!block || hp() != 75)
            return fail("Play modified the scene component");
        if (w.catalog_->graphTrace) {
            auto& trace = w.catalog_->graphTrace();
            trace.arm(41, 0, Alpha::Engine::BehaviorTrace::Break::Executed, 99);
            auto* update = trace.begin(41, 0);
            if (!update) return fail("Graph could not capture a Play update");
            trace.mark(*update, 99, 2.0, 150);
            if (auto result = w.play_.tick(w.runtime_); !result) return result;
            if (!w.play_.paused || w.play_.frames != 2 || w.play_.step)
                return fail("A graph breakpoint did not pause at the frame boundary");
            if (auto result = w.play_.tick(w.runtime_); !result) return result;
            if (w.play_.frames != 2) return fail("Graph breakpoint advanced a paused frame");
            w.play_.paused = false;
            if (auto result = w.play_.tick(w.runtime_); !result) return result;
            if (w.play_.paused || w.play_.frames != 3) return fail("Graph paused again after resume");
        }
        if (auto result = clickToolbar(playStop, false); !result)
            return result;
        w.document_.edit.scene().objects.clear();
        w.document_.edit.scene().append({"Main Camera", "Camera", 0, 0, 60, 100, "#cccccc", 500});
        w.addObject();
        if (auto result = attach("spin"); !result)
            return result;
        if (auto result = w.document_.save(); !result)
            return result;
        if (auto result = w.document_.load(); !result)
            return result;
        if (auto result = checkNavigation(true); !result)
            return result;
        w.ui_.mouse.x = w.scene_.view.area.x + w.scene_.view.area.w / 2;
        w.ui_.mouse.y = w.scene_.view.area.y + w.scene_.view.area.h / 2;
        w.ui_.mouse.inside = w.ui_.mouse.pressed = true;
        if (auto result = w.viewport(); !result)
            return result;
        if (w.document_.edit.index != 1)
            return fail("3D picking failed");
        if (auto result = clickToolbar(playStop, true); !result)
            return result;
        auto* cube = w.play_.object(w.runtime_, 1);
        if (!cube)
            return fail("Missing 3D instance");
        auto* primitive = cube->getComponent<Levels::Primitive3D>();
        if (!primitive || primitive->shape != Levels::Primitive3D::Shape::Cube)
            return fail("Missing live cube geometry");
        primitive->shape = Levels::Primitive3D::Shape::Pyramid;
        primitive->color = 0x123abc;
        LiveInspector live(*w.document_.edit.object(), *cube);
        if (live.value.legacyRole() != "Pyramid" || live.value.color != "#123abc")
            return fail("Inspector lost live primitive data");
        if (cube->transform().rotation.y <= 0)
            return fail("Spin component did not run");
        cube->transform().position.x = 2;
        const auto rotationY = cube->transform().rotation.y;
        auto& view3D = w.scene_.view;
        const auto& camera3D = w.document_.edit.scene().objects[0];
        const auto center = TransformTool::project(camera3D.placement().transform(), camera3D,
                                                  view3D.area, cube->transform().position);
        w.select(-1);
        if (auto s = livePointer(center.x, center.y, true, false, true); !s) return s;
        if (!w.showingPlay() || w.document_.edit.index != 1) return fail("Alt click missed the live 3D primitive");
        w.select(-1);
        view3D.world.camera().reset();
        if (auto s = clickView(ViewportTabs::Scene); !s) return s;
        if (auto s = livePointer(center.x, center.y, true, false); !s) return s;
        if (auto s = livePointer(center.x, center.y, false, true); !s) return s;
        if (w.document_.edit.index != 1) return fail("Scene missed the moved 3D primitive");
        if (auto* camera = w.play_.object(w.runtime_, 0)) {
            camera->setActive(false);
            const auto preview = w.liveScene_.sync(w.document_, w.runtime_, w.play_, view3D);
            const int fallback = preview.scene->edit.scene().camera();
            camera->setActive(true);
            if (fallback < 0 || w.liveScene_.source(fallback) != -1 || w.liveScene_.source(0) != 1)
                return fail("Inactive camera lost the preview or shifted the live selection");
        }
        if (auto result = w.frame(); !result)
            return result;
        if (!w.play_.playing())
            return fail(w.message_);
        if (w.showingPlay() || cube->transform().rotation.y == rotationY || w.document_.edit.object()->x)
            return fail("3D Scene did not isolate its preview from the running simulation");
        if (auto result = clickToolbar(playStop, false); !result)
            return result;
        if (!w.document_.edit.object() || w.document_.edit.object()->x != 0)
            return fail("Stop failed");
        return w.frame();
    }
};
}
