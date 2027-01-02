#include "ProjectBuild.hpp"
#include "ProjectLauncher.hpp"
#include "RecentProjects.hpp"
#include "vcs/DiffView.hpp"
#include "panels/ProfileBudget.hpp"
#include "vcs/WorkspaceBinding.hpp"
#include "tests/WorkspaceChecks.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <Alpha/Contracts/IO.hpp>

static int runEditor(int argc, char** argv, std::optional<Editor::BuildCleanup>& cleanup) {
    using namespace Alpha::Engine;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc >= 2 && std::string_view(argv[1]) == "--diff") return Editor::Vcs::externalDiff(argc, argv);
    if (argc >= 2 && std::string_view(argv[1]) == "--check-profile") return Editor::checkProfile(argc, argv);
    Editor::Vcs::WorkspaceBinding versioning;
    if (argc == 3 && std::string_view(argv[1]) == "--sync-assets") {
        const auto root = Editor::ProjectLocation::root(argv[2]);
        if (root.empty()) {
            Alpha::IO::err() << "Expected an AlphaEngine project directory\n";
            return 1;
        }
        versioning.start(root, false);
        if (auto result = Editor::ProjectAssets::synchronize(root); !result) {
            Alpha::IO::err() << result.error() << '\n';
            return 1;
        }
        Alpha::IO::out() << "Synchronized asset GUIDs and references in " << root << '\n';
        return 0;
    }
    auto report = [](const auto& result) {
        Alpha::IO::err() << result.error() << '\n';
        return 1;
    };
    auto requested = Editor::ProjectLocation::requested(argc, argv);
    if (!requested) return report(requested);
    bool check = false, scenes = false, releases = false;
    auto options = Game::parseLaunch(argc, argv, "AlphaEditor",
                                     [&](std::string_view flag, int&, int, char**) -> Status {
                                         if (flag == "--build-releases") {
                                             releases = true;
                                             return {};
                                         }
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
    const bool interactive = !check && !scenes && !releases && !options->config.headless;
    auto& project = Editor::project;
    auto prepare = [&](const std::filesystem::path& directory) {
        Editor::EditorProject candidate;
        auto assets = [&](const auto& root) {
            versioning.start(root, interactive);
            auto status = Editor::ProjectAssets::synchronize(root);
            if (!status && interactive && status.error().contains("Perforce read-only.")) {
                Alpha::IO::err() << "Asset synchronization deferred. " << status.error() << '\n';
                return Status{};
            }
            return status;
        };
        if (!Editor::ProjectBuild{candidate}.open(directory, assets)) return false;
        project = std::move(candidate);
        return true;
    };
    if (requested->empty()) {
        if (check || scenes || releases || (!interactive && !options->frames)) {
            Alpha::IO::err() << "Expected a project directory for non-interactive launch\n";
            return 1;
        }
        auto opened = Editor::launchProjects(argv[0], *options, prepare);
        if (!opened) return report(opened);
        if (!*opened) return 0;
    } else if (!prepare(*requested)) {
        Alpha::IO::err() << "Cannot open or build game module in " << *requested << '\n';
        return 1;
    }
    if (releases) {
        Editor::Output output;
        Editor::Build build(output);
        if (auto status = build.release(); !status) return report(status);
        auto status = build.finish();
        output.flush();
        for (const auto& line : output.lines) Alpha::IO::out() << line.text << '\n';
        return status ? 0 : report(status);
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
        Alpha::IO::InputFile plugins(project.build / "editor.modules");
        for (std::string file; Alpha::IO::getline(plugins,file);) {
            if (file.empty() || std::filesystem::path(file).filename()!=file)
                return fail("Invalid game module filename");
            if (auto result = game->loadModule(project.bin/"modules"/file); !result) return result;
        }
        auto path = project.root / "assets/scenes.json";
        if (check) {
            // A failed module load can leave its test directory behind. Never
            // reuse it or clean the files of a concurrent editor check.
            auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            std::error_code ec;
            for (unsigned attempt = 0; ; ++attempt) {
                path = project.bin / ("editor-check-" + std::to_string(stamp) + "-" + std::to_string(attempt)) / "scene.json";
                if (std::filesystem::create_directory(path.parent_path(), ec)) break;
                if (ec || attempt == 15) return fail("Cannot create editor test directory");
            }
        }
        if (interactive) versioning.beginEdits(project.root);
        Editor::Workspace workspace(*game, path, modules);
        if (!check && !scenes)
            workspace.capture();
        if (auto result = workspace.start(); !result)
            return result;
        if (interactive && !options->frames) {
            if (auto status = Editor::RecentProjects{}.remember(project.root); !status)
                Alpha::IO::err() << "Cannot save recent projects: " << status.error() << '\n';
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
    auto status = cleanup->run([](const auto& path) { Alpha::IO::out() << "Cleaning " << path << '\n'; });
    if (status) return 0;
    Alpha::IO::err() << status.error() << '\n';
    return 1;
}
