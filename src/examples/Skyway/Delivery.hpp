#pragma once

#include "Course.hpp"

namespace Skyway {
// A checkpoint is the first roof after each run of six obstacles. Parcels
// survive between legs. On impact only the current leg needs to be repeated.
struct Delivery {
    using Button = Course::Button;
    enum class State { Endless, Ready, Running, Arrived, Retry, Won, Lost };
    enum class Miss { Block, Gap, Gate };
    static constexpr unsigned legs = 3, sections = 6, maxTries = 3;
    static constexpr int gateRadius = 64;
    State state{State::Endless};
    Miss miss{};
    unsigned delivered{}, tries{maxTries};

    static constexpr int destination(unsigned leg) {
        return leg == 0 ? -96 : leg == 1 ? 96 : 0;
    }
    int remaining(const Course& game) const {
        return int((delivered + 1) * sections - game.segment) * Course::length - game.progress;
    }
    void startLeg(Course& game) {
        game = {};
        game.segment = delivered * sections;
        if (delivered) game.x = game.camera = destination(delivered - 1);
        state = State::Running;
    }
    void failAttempt(Miss reason) {
        miss = reason;
        state = --tries ? State::Retry : State::Lost;
    }
    // Drive the same controls as a player, including the checkpoint prompts.
    Alpha::Engine::GameInput replayInput(const Course& game) const {
        Alpha::Engine::GameInput input{};
        if (state != State::Running) {
            input.pressed = static_cast<unsigned short>(Button::Start);
            return input;
        }
        const int goal = destination(delivered);
        if (game.x != goal)
            input.buttons = static_cast<unsigned short>(game.x < goal ? Button::Right : Button::Left);
        const int obstacle = Course::gap(game.segment) ? Course::length - 48 : Course::length / 2;
        if (game.progress == obstacle - 96) input.pressed = static_cast<unsigned short>(Button::Cross);
        return input;
    }
    void step(Course& game, Alpha::Engine::GameInput keys) {
        if (keys.down(Button::Select)) {
            const bool enter = state == State::Endless;
            *this = {};
            game = {};
            if (enter) state = State::Ready;
            return;
        }
        if (state == State::Endless) {
            game.step(keys);
            return;
        }
        if (state != State::Running) {
            if (keys.down(Button::Start)) {
                if (state == State::Won || state == State::Lost) *this = {};
                startLeg(game);
            }
            return;
        }

        game.step(keys);
        if (game.paused) return;
        if (game.flash) {
            failAttempt(Course::gap(game.segment) ? Miss::Gap : Miss::Block);
        } else if (remaining(game) == 0) {
            if (std::abs(game.x - destination(delivered)) > gateRadius) {
                failAttempt(Miss::Gate);
            } else {
                state = ++delivered == legs ? State::Won : State::Arrived;
            }
        }
    }
};
} // namespace Skyway
