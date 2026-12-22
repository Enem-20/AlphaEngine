#include "Workspace.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <iostream>

int main(int argc, char** argv) {
    using namespace Alpha::Engine;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
#if defined(__linux__)
    SDL_SetHintWithPriority("SDL_VIDEO_X11_XINPUT2", "0", SDL_HINT_DEFAULT);
#endif
    bool check = false, scenes = false;
    auto options = Game::parseLaunch(argc, argv, ALPHA_GAME_NAME,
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
    options->config.windowTitle = ALPHA_GAME_NAME " - AlphaEngine";
    options->config.width = 1360;
    options->config.height = 810;
    if (std::none_of(argv + 1, argv + argc, [](std::string_view flag) { return flag == "--max-fps"; }))
        options->config.maxFps = 120;
    auto bin = detail::executableDirectory(argv[0]);
    if (!bin)
        return report(bin);
    Editor::PlayModules modules(*bin);
    auto game = Game::create(argv[0], options->config);
    if (!game)
        return report(game);
    auto run = [&]() -> Status {
        auto path = std::filesystem::path(ALPHA_PROJECT_ROOT) / "assets/scenes.json";
        if (check) {
            path = *bin / "editor-check" / "scene.json";
            std::error_code ec;
            if (!std::filesystem::create_directory(path.parent_path(), ec))
                return fail("Cannot create editor test directory");
        }
        Editor::Workspace workspace(*game, path, modules);
        if (!check && !scenes)
            workspace.capture();
        if (auto result = workspace.start(); !result)
            return result;
        if (scenes) return workspace.checkScenes();
        if (check) {
            auto script = path.parent_path() / "test.lua";
            auto status = workspace.check(script);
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
