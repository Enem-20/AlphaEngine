#pragma once

#include "Course.hpp"

namespace Skyway {
// A stage is one checkpoint. Generate its short, bounded course only at
// the checkpoint. Input, collision checks and rendering read the same marks.
struct Manifest {
    enum class Kind { Block, Gap, Tower, Parcel, Beacon, Gate };
    struct Mark {
        Kind kind;
        int x;
        int at() const { return kind == Kind::Gap ? Course::length - 48 : Course::length / 2; }
        bool pickup() const { return kind == Kind::Parcel || kind == Kind::Beacon; }
    };
    static constexpr unsigned districts = 6, jobs = 4, stages = 3;
    static constexpr unsigned total = districts * jobs * stages;
    static constexpr unsigned maxLength = 22;
    Mark marks[maxLength]{};
    unsigned checkpoint{}, length{}, required{};
    unsigned district() const { return checkpoint / (jobs * stages); }
    unsigned job() const { return checkpoint / stages % jobs; }
    unsigned stage() const { return checkpoint % stages; }
    int radius() const { return district() % 2 ? 36 : 52; }
    int wind() const {
        if (district() < 2) return 0;
        return (district() + stage() + job()) % 2 ? 1 : -1;
    }
    // Each contract has a distinct rhythm. The first two districts introduce
    // the rules, later routes use stronger constraints and airborne drift.
    void plan(unsigned index) {
        using K = Kind;
        constexpr Kind phrases[][8]{
            {K::Parcel, K::Block, K::Gap, K::Parcel, K::Gate, K::Gap, K::Block, K::Parcel},
            {K::Tower, K::Parcel, K::Gap, K::Tower, K::Gate, K::Parcel, K::Tower, K::Gap},
            {K::Beacon, K::Gap, K::Gate, K::Block, K::Beacon, K::Tower, K::Beacon, K::Gap},
            {K::Gate, K::Beacon, K::Tower, K::Gap, K::Parcel, K::Gate, K::Block, K::Gap}
        };
        checkpoint = index;
        length = 16 + 2 * job();
        required = 0;
        unsigned seed = 0x2f79b341u + 173u * checkpoint;
        for (unsigned i = 0; i < length; ++i) {
            seed = 1664525u * seed + 1013904223u;
            auto kind = phrases[job()][(i + stage() * 3 + district()) % 8];
            if (district() >= 4 && kind == K::Block) kind = K::Tower;
            if (i + 1 == length) kind = K::Gate;
            const int lane = (int((seed >> 16) % 3) - 1) * 96;
            marks[i] = {kind, lane};
            if (marks[i].pickup()) ++required;
        }
        if (district() < 4 && required > 1) --required;
    }
};

struct Campaign {
    using Kind = Manifest::Kind;
    using Mark = Manifest::Mark;
    using Input = Alpha::Engine::GameInput;
    using Button = Course::Button;
    enum class State { Briefing, Running, Retry, Restart, Won };
    enum class Miss { None, Block, Gap, Tower, Gate, Quota };
    Manifest route;
    State state{State::Briefing};
    Miss miss{};
    unsigned tries{3}, collected{}, feedback{};
    bool picked{};

    Campaign() { route.plan(0); }
    unsigned next(const Course& game) const {
        return game.segment + unsigned(game.progress > route.marks[game.segment].at());
    }
    void start(Course& game, unsigned checkpoint) {
        game = {};
        route.plan(checkpoint);
        state = State::Running;
        collected = feedback = 0;
        miss = Miss::None;
    }
    void hit(Miss reason) {
        miss = reason;
        state = --tries ? State::Retry : State::Restart;
    }
    void check(const Course& game, const Mark& mark) {
        const int offset = std::abs(game.x - mark.x);
        switch (mark.kind) {
        case Kind::Block: if (offset < 43 && game.y < 58) hit(Miss::Block); break;
        case Kind::Gap: if (game.y < 16) hit(Miss::Gap); break;
        case Kind::Tower: if (offset < 55) hit(Miss::Tower); break;
        case Kind::Gate: if (offset > route.radius()) hit(Miss::Gate); break;
        case Kind::Parcel:
        case Kind::Beacon:
            picked = offset <= route.radius() && (mark.kind == Kind::Parcel ? game.y < 40 : game.y >= 80);
            collected += picked;
            feedback = 32;
            break;
        }
    }
    void step(Course& game, Input keys) {
        if (state != State::Running) {
            if (!keys.down(Button::Start)) return;
            if (state == State::Won) {
                tries = 3;
                start(game, 0);
            } else if (state == State::Restart) {
                tries = 3;
                start(game, route.checkpoint - route.stage());
            } else start(game, route.checkpoint);
            return;
        }
        if (game.paused && keys.down(Button::Select)) {
            start(game, route.checkpoint);
            return;
        }
        const auto& mark = route.marks[game.segment];
        const bool contact = game.progress == mark.at();
        game.step(keys, false, {game.y ? route.wind() : 0, true});
        if (game.paused) return;
        if (feedback) --feedback;
        if (contact) check(game, mark);
        if (game.segment != route.length) return;
        if (collected < route.required) {
            // Keep the final roof visible behind the failure card.
            --game.segment;
            game.progress = Course::length - Course::stride;
            hit(Miss::Quota);
            return;
        }
        const auto following = route.checkpoint + 1;
        if (following == Manifest::total) {
            state = State::Won;
            --game.segment;
            game.progress = Course::length - Course::stride;
        } else {
            start(game, following);
            if (!route.stage()) {
                tries = 3;
                state = State::Briefing;
            }
        }
    }
    // Use the exact same buttons and movement as the player. Start steering
    // towards the next target after a contact, including over open gaps.
    Input replayInput(const Course& game) const {
        Input result{};
        if (state != State::Running || game.paused) {
            result.pressed = static_cast<unsigned short>(Button::Start);
            return result;
        }
        const auto i = next(game);
        if (i == route.length) return result;
        const auto& mark = route.marks[i];
        auto goal = mark.x;
        if (mark.kind == Kind::Tower) goal = mark.x < 0 ? 0 : -96;
        if (mark.kind == Kind::Gap && i + 1 < route.length) goal = route.marks[i + 1].x;
        if (std::abs(game.x - goal) >= 2)
            result.buttons = static_cast<unsigned short>(game.x < goal ? Button::Right : Button::Left);
        if (game.segment == i && game.progress == mark.at() - 96 &&
            (mark.kind == Kind::Gap || mark.kind == Kind::Block || mark.kind == Kind::Beacon))
            result.pressed = static_cast<unsigned short>(Button::Cross);
        return result;
    }
};
} // namespace Skyway
