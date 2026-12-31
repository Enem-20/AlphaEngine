#include <Alpha/Engine/Win98.hpp>
#include "../Pentium/Game.hpp"

namespace {
constexpr bool check(Pentium::Game& game) {
    using Pentium::Position;
    if (game.player.x != 20 || game.player.y != 96 || game.score || game.patrol.size() != 5) return false;
    update(game, 2);
    if (game.player.x != 22 || game.patrol.get<Position>(0)->y != 24) return false;
    update(game, 16);
    return game.player.x == 20 && game.patrol.get<Position>(0)->y == 22;
}
static_assert([] { Pentium::Game game; return check(game); }());
}

int Alpha::Engine::Win98::application(Mode mode) noexcept {
    Pentium::Game game;
    if (mode == Mode::selfTest) {
        if (!check(game)) return 1;
        Canvas canvas;
        draw(game, canvas);
        const auto* pixels = canvas.pixels();
        if (pixels[96 * Canvas::width + 20] != 11 || pixels[22 * Canvas::width + 60] != 4 ||
            pixels[3 * Canvas::width + 6] != 14) return 2;
        canvas.fill(-2, -2, 3, 3, 7);
        return pixels[0] != 7 || pixels[1] != 0;
    }
    return run("Pixel Relay", [&](Canvas& canvas, unsigned keys) {
        update(game, keys);
        draw(game, canvas);
    }, mode == Mode::smoke ? 12 : 0);
}
