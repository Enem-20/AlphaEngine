#include "ProjectBuild.hpp"
#include "ProjectLauncher.hpp"
#include "RecentProjects.hpp"
#include "vcs/DiffView.hpp"
#include "vcs/WorkspaceBinding.hpp"
#include "tests/WorkspaceChecks.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <iostream>

static int runEditor(int argc, char** argv, std::optional<Editor::BuildCleanup>& cleanup) {
    using namespace Alpha::Engine;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc >= 2 && std::string_view(argv[1]) == "--diff") return Editor::Vcs::externalDiff(argc, argv);
    Editor::Vcs::WorkspaceBinding versioning;
    if (argc == 3 && std::string_view(argv[1]) == "--sync-assets") {
        const auto root = Editor::ProjectLocation::root(argv[2]);
        if (root.empty()) {
            std::cerr << "Expected an AlphaEngine project directory\n";
            return 1;
        }
        versioning.start(root, false);
        if (auto result = Editor::ProjectAssets::synchronize(root); !result) {
            std::cerr << result.error() << '\n';
            return 1;
        }
        std::cout << "Synchronized asset GUIDs and references in " << root << '\n';
        return 0;
    }
    auto report = [](const auto& result) {
        std::cerr << result.error() << '\n';
        return 1;
    };
    auto requested = Editor::ProjectLocation::requested(argc, argv);
    if (!requested) return report(requested);
    bool check = false, scenes = false;
    auto options = Game::parseLaunch(argc, argv, "AlphaEditor",
                                     [&](std::string_view flag, int&, int, char**) -> Status {
                                         if (flag == "--check-scenes") {
                                             scenes = true;
                                             return {};
                                         }
                                         if (flag != "--check-editor")
                                             return fail("Unknown editor option");
                                         check = true;
                                         return {};
                                     });
    if (!options) return report(options);
    const bool interactive = !check && !scenes && !options->config.headless;
    auto& project = Editor::project;
    auto prepare = [&](const std::filesystem::path& directory) {
        Editor::EditorProject candidate;
        auto assets = [&](const auto& root) {
            versioning.start(root, interactive);
            auto status = Editor::ProjectAssets::synchronize(root);
            if (!status && interactive && status.error().contains("Perforce read-only.")) {
                std::cerr << "Asset synchronization deferred. " << status.error() << '\n';
                return Status{};
            }
            return status;
        };
        if (!Editor::ProjectBuild{candidate}.open(directory, assets)) return false;
        project = std::move(candidate);
        return true;
    };
    if (requested->empty()) {
        if (check || scenes || (!interactive && !options->frames)) {
            std::cerr << "Expected a project directory for non-interactive launch\n";
            return 1;
        }
        auto opened = Editor::launchProjects(argv[0], *options, prepare);
        if (!opened) return report(opened);
        if (!*opened) return 0;
    } else if (!prepare(*requested)) {
        std::cerr << "Cannot open or build game module in " << *requested << '\n';
        return 1;
    }
    options->name = project.name.c_str();
    options->config.windowTitle = project.title.c_str();
    options->config.width = 1360;
    options->config.height = 810;
    if (std::none_of(argv + 1, argv + argc, [](std::string_view flag) { return flag == "--max-fps"; }))
        options->config.maxFps = 120;
    options->config.assetRoot = project.bin/"assets";
    Editor::PlayModules modules(project.bin,project.library);
    auto game = Game::create(argv[0], options->config);
    if (!game)
        return report(game);
    auto run = [&]() -> Status {
        std::ifstream plugins(project.build / "editor.modules");
        for (std::string file; std::getline(plugins,file);) {
            if (file.empty() || std::filesystem::path(file).filename()!=file)
                return fail("Invalid game module filename");
            if (auto result = game->loadModule(project.bin/"modules"/file); !result) return result;
        }
        auto path = project.root / "assets/scenes.json";
        if (check) {
            path = project.bin / "editor-check" / "scene.json";
            std::error_code ec;
            if (!std::filesystem::create_directory(path.parent_path(), ec))
                return fail("Cannot create editor test directory");
        }
        if (interactive) versioning.beginEdits(project.root);
        Editor::Workspace workspace(*game, path, modules);
        if (!check && !scenes)
            workspace.capture();
        if (auto result = workspace.start(); !result)
            return result;
        if (interactive && !options->frames) {
            if (auto status = Editor::RecentProjects{}.remember(project.root); !status)
                std::cerr << "Cannot save recent projects: " << status.error() << '\n';
        }
        if (scenes) return Editor::WorkspaceChecks{workspace}.checkScenes();
        if (check) {
            auto script = path.parent_path() / "test.lua";
            auto status = Editor::WorkspaceChecks{workspace}.check(script);
            std::error_code ec;
            std::filesystem::remove(path, ec);
            std::filesystem::remove(script, ec);
            std::filesystem::remove(path.parent_path() / "limits.json", ec);
            std::filesystem::remove_all(path.parent_path() / "hierarchy", ec);
            std::filesystem::remove_all(path.parent_path() / "scenes", ec);
            std::filesystem::remove(path.parent_path(), ec);
            return status;
        }
        auto result = Game::loop(*game, *options, [&](float dt) { return workspace.frame(dt); });
        if (!result)
            return fail(result.error());
        cleanup = workspace.takeCleanup();
        return {};
    };
    auto result = run();
    auto stopped = game->shutdown();
    if (!result)
        return report(result);
    return stopped ? 0 : report(stopped);
}

int main(int argc, char** argv) {
    std::optional<Editor::BuildCleanup> cleanup;
    int code = runEditor(argc, argv, cleanup);
    if (code || !cleanup) return code;
    auto status = cleanup->run([](const auto& path) { std::cout << "Cleaning " << path << '\n'; });
    if (status) return 0;
    std::cerr << status.error() << '\n';
    return 1;
}
