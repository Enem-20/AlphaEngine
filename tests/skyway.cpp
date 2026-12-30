#include "Check.hpp"
#include "../src/examples/Skyway/Course.hpp"

int main() {
    using Skyway::Course;
    using Alpha::Engine::GameButton;
    constexpr auto start = static_cast<unsigned short>(GameButton::Start);
    constexpr auto cross = static_cast<unsigned short>(GameButton::Cross);
    constexpr auto left = static_cast<unsigned short>(GameButton::Left);
    Course game;
    game.step({.pressed = start});
    game.step({.buttons = left});
    CHECK(game.paused && !game.tick && !game.progress && !game.x);
    game.step({.pressed = start});
    CHECK(!game.paused && game.tick == 1);
    game.step({.pressed = cross});
    CHECK(game.y == 16);
    game.step({.pressed = cross});
    CHECK(game.y == 31);
    for (unsigned i = 0; i < 64; ++i) game.step({.buttons = left});
    CHECK(!game.y && game.x == -Course::halfWidth + 16 && game.segment == 1);
    Course missed;
    missed.score = 4;
    for (int i = 0; i < 33; ++i) missed.step({});
    CHECK(!missed.score && missed.flash);
    Course replay;
    for (int i = 0; i < 1200; ++i) {
        replay.step({}, true);
        CHECK(!replay.flash && replay.progress >= 0 && replay.progress < Course::length);
    }
    CHECK(replay.score == 19 && replay.segment == 18);
}
