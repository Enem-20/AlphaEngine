#include <Alpha/Engine/Game.hpp>

Alpha::Engine::Config Alpha::Engine::gameConfig() {
    return {.width = 320, .height = 240, .title = "Mesh benchmark", .maxFps = 60};
}
