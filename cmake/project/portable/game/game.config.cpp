#include <Alpha/Engine/Game.hpp>

Alpha::Engine::Config Alpha::Engine::gameConfig() {
    return {.width = 320, .height = 240, .title = "Glider", .maxFps = 60};
}
