#include <Alpha/Engine/Game.hpp>
Alpha::Engine::GameConfig Alpha::Engine::gameConfig() {
    GameConfig config;
    config.title="Waves";
#if WAVE_UNCAPPED
    config.maxFps = 0;
#endif
    return config;
}
