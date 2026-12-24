#include "ProjectBuild.hpp"
#include "tests/WorkspaceChecks.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <iostream>

int main(int argc, char** argv) {
    using namespace Alpha::Engine;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
#if defined(__linux__)
    SDL_SetHintWithPriority("SDL_VIDEO_X11_XINPUT2", "0", SDL_HINT_DEFAULT);
#endif
    if (!Editor::ProjectBuild{Editor::project}.open(argc,argv)) {
        std::cerr << "Usage: AlphaEditor <project directory> [options]\nCannot open or build game module\n";
        return 1;
    }
    auto& project = Editor::project;
    bool check = false, scenes = false;
    auto options = Game::parseLaunch(argc, argv, project.name.c_str(),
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
    auto report = [](const auto& result) {
        std::cerr << result.error() << '\n';
        return 1;
    };
    if (!options)
        return report(options);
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
        Editor::Workspace workspace(*game, path, modules);
        if (!check && !scenes)
            workspace.capture();
        if (auto result = workspace.start(); !result)
            return result;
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
        return {};
    };
    auto result = run();
    auto stopped = game->shutdown();
    if (!result)
        return report(result);
    return stopped ? 0 : report(stopped);
}
