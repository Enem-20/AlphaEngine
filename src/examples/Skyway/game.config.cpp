#include <Alpha/Engine/Game.hpp>

Alpha::Engine::GameConfig Alpha::Engine::gameConfig() {
    GameConfig config;
    config.title = "Skyway";
    if constexpr (SKYWAY_UNCAPPED) {
        config.maxFps = 0;
        if constexpr (SKYWAY_IMMEDIATE) config.presentMode = PresentMode::Immediate;
    }
    return config;
}
