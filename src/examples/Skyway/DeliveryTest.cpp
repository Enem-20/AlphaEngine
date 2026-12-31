#include "Delivery.hpp"

#include <cstdio>
#include <cstdlib>

using Skyway::Course;
using Skyway::Delivery;
using State = Delivery::State;
using Button = Course::Button;
using Alpha::Engine::GameInput;

#define CHECK(value) do { if (!(value)) { std::fprintf(stderr, "Delivery line %d: %s\n", __LINE__, #value); std::abort(); } } while (false)

constexpr GameInput press(Button button) { return {.pressed = static_cast<unsigned short>(button)}; }
constexpr auto start = press(Button::Start);
constexpr auto selectMode = press(Button::Select);

struct Run {
    Course game;
    Delivery order;
    void step(GameInput keys = {}) { order.step(game, keys); }
    void play(int goal, bool jumpGaps = true) {
        // Drive the actual movement and collision code without injecting a
        // score, resetting a checkpoint or skipping time.
        for (int frame = 0; frame < int(Delivery::sections * Course::length / Course::stride); ++frame) {
            const bool gap = Course::gap(game.segment);
            GameInput input;
            if (game.x != goal)
                input.buttons = static_cast<unsigned short>(game.x < goal ? Button::Right : Button::Left);
            if (game.progress == (gap ? Course::length - 48 : Course::length / 2) - 96 && (!gap || jumpGaps))
                input.pressed = press(Button::Cross).pressed;
            step(input);
            if (order.state != State::Running) return;
        }
    }
};

int main() {
    Run replay;
    replay.order.state = State::Ready;
    unsigned wins{};
    for (int frame = 0; frame < 1260; ++frame) {
        replay.step(replay.order.replayInput(replay.game));
        CHECK(replay.order.tries == Delivery::maxTries);
        if (replay.order.state == State::Won) ++wins;
    }
    CHECK(wins == 1 && replay.order.state == State::Running);
    Run run;
    run.step();
    CHECK(run.game.tick == 1 && run.order.state == State::Endless);
    run.step(selectMode);
    run.step(press(Button::Cross));
    CHECK(run.order.state == State::Ready && !run.game.tick);
    run.step(start);
    run.step(start);
    run.step(press(Button::Cross));
    CHECK(run.game.paused && !run.game.tick && run.order.tries == 3);
    run.step(start);
    for (int i = 0; i < 32; ++i) run.step();
    CHECK(run.order.state == State::Retry && run.order.miss == Delivery::Miss::Block);
    const auto tick = run.game.tick;
    for (int i = 0; i < 120; ++i) run.step();
    CHECK(run.order.tries == 2 && run.game.tick == tick);
    run.step(start);
    run.play(-96, false);
    CHECK(run.order.state == State::Retry && run.order.miss == Delivery::Miss::Gap);
    run.step(start);
    run.play(96);
    CHECK(run.order.state == State::Lost && run.order.miss == Delivery::Miss::Gate && !run.order.tries);
    run.step();
    CHECK(run.order.state == State::Lost);
    run.step(start);
    CHECK(run.order.tries == 3 && !run.game.progress && !run.order.delivered);

    run.play(-32); // Inner edge of the left gate.
    CHECK(run.order.state == State::Arrived && run.order.delivered == 1);
    run.step(start);
    run.play(-96);
    CHECK(run.order.state == State::Retry && run.order.tries == 2 && run.order.delivered == 1);
    run.step(start);
    CHECK(run.game.segment == 6 && !run.game.progress && !run.game.y && !run.game.flash);
    run.play(96);
    CHECK(run.order.state == State::Arrived && run.order.delivered == 2);
    run.step(start);
    run.play(0);
    CHECK(run.order.state == State::Won && run.order.delivered == 3 && run.order.tries == 2);
    run.step(press(Button::Cross));
    CHECK(run.order.state == State::Won);
    run.step(start);
    CHECK(run.order.state == State::Running && !run.order.delivered && !run.game.segment && run.order.tries == 3);
    run.step(selectMode);
    CHECK(run.order.state == State::Endless && !run.game.tick);
    for (int i = 0; i < 1200; ++i) run.game.step({}, true);
    CHECK(run.game.score == 19 && run.game.segment == 18 && !run.game.flash);
}
