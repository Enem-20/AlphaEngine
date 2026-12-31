#include "Check.hpp"
#include <Alpha/Engine/Authoring/SimulationBinding.hpp>
#include <Alpha/Engine/Authoring/SimulationTimeline.hpp>
#include <Alpha/Engine/Simulation.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;

namespace {
struct GameState {
    Game::FixedSimulation<GameInput, 60> sim;
    unsigned ticks{}, score{};
    auto& simulation() { return sim; }
    Status advanceSimulation(Runtime& runtime, float dt) {
        return sim.advance(runtime, *this, dt, [] { return GameInput{unsigned(GameButton::Right)}; },
            [&](float, const GameInput& pad) -> Status {
                ++ticks;
                score += pad.held(GameButton::Right);
                return {};
            }, [&](auto& digest) { digest.add(score); });
    }
};
struct Adapter {
    static GameState& debugGame(void* data) { return *static_cast<GameState*>(data); }
    struct PanelScope { explicit PanelScope(void*) {} };
    static void* panels(void*) { return nullptr; }
};
struct Unsupported { static int& debugGame(void* data) { return *static_cast<int*>(data); } };

void checkPlayRate() {
    PlayRate rate;
    CHECK(rate.index() == 3 && rate.value() == 1.f);
    CHECK(!rate.select(~0u) && rate.value() == 1.f);
    for (unsigned i = 0; i < PlayRate::speeds.size(); ++i) {
        CHECK(rate.select(i) && rate.index() == i);
        CHECK(rate.delta(.05f, true, false, 60) == 0.f);
        CHECK(rate.delta(.05f, true, true, 120) == 1.f / 120);
        CHECK(rate.delta(.05f, true, true, 0) == 1.f / 60);
        Game::FixedClock<60> clock;
        constexpr unsigned expected[]{6, 15, 30, 60, 120};
        for (unsigned frame = 0; frame < 60; ++frame) {
            MUST(clock.advance(rate.delta(1.f / 60, false, false, 60), [](float dt) -> Status {
                CHECK(dt == 1.f / 60);
                return {};
            }));
        }
        CHECK(clock.ticks() == expected[i] && !clock.dropped());
    }
    CHECK(rate.delta(.1f, false, false, 60) == .1f);
}
}

int main(int, char** argv) {
    checkPlayRate();
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    SimulationTimeline timeline;
    auto game = std::make_unique<GameState>();
    CHECK_ERROR(timeline.record(timeline.info(simulationBinding<Unsupported>(), game.get())));
    const auto api = simulationBinding<Adapter>();
    auto state = [&] { return timeline.info(api, game.get()); };
    unsigned restarts{};
    bool paused = true, step = true;
    auto prepare = [&] {
        MUST(timeline.prepare(api, game, runtime, paused, step, [&]() -> Status {
            ++restarts;
            game = std::make_unique<GameState>();
            return {};
        }));
    };
    CHECK_ERROR(timeline.replay(state()));
    MUST(timeline.record(state()));
    CHECK(timeline.active() && !restarts);
    prepare();
    CHECK(!paused && !step && state().recording && state().capacity == 3600);
    PlayRate rate;
    CHECK(rate.select(2));
    for (int i=0; i<160; ++i)
        MUST(game->advanceSimulation(runtime, rate.delta(1.f / 60, paused, step, state().hz)));
    CHECK(state().total == 80 && game->score == 80);
    CHECK_ERROR(timeline.seek(state(), 81));
    MUST(timeline.seek(state(), 70));
    prepare();
    CHECK(paused && state().seeking && state().tick <= 32);
    while (state().seeking) prepare();
    CHECK(restarts == 2 && game->ticks == 70 && game->score == 70);
    MUST(timeline.seek(state(), 80));
    while (state().seeking) prepare();
    CHECK(restarts == 2 && game->ticks == 80 && state().atEnd());
    MUST(timeline.seek(state(), 0));
    prepare();
    CHECK(restarts == 3 && !state().seeking && !game->ticks && paused);
    ++game->score;
    MUST(timeline.seek(state(), 5));
    prepare();
    CHECK(state().mismatch == 1 && state().atEnd() && !state().seeking);
    CHECK(state().reason == "Game audit values changed" && state().actual != state().expected);
    MUST(timeline.replay(state()));
    prepare();
    CHECK(restarts == 4 && !paused && !state().mismatch && state().replaying);
    CHECK(rate.select(4));
    for (int i=0; i<40; ++i)
        MUST(game->advanceSimulation(runtime, rate.delta(1.f / 60, paused, step, state().hz)));
    CHECK(!state().mismatch && state().atEnd() && state().tick == 80 && game->score == 80);
    timeline.clear(api, game.get());
    CHECK(!timeline.active() && !state().total && !state().replaying);
}
