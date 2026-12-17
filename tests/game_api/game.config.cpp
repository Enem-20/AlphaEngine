#include <Alpha/Engine/Game.hpp>

Alpha::Engine::GameConfig Alpha::Engine::gameConfig() {
    return {.title = "Game API", .workers = 1, .silent = true};
}
