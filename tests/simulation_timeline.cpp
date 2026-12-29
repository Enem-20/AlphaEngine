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
}

int main(int, char** argv) {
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
    for (int i=0; i<80; ++i) MUST(game->advanceSimulation(runtime, 1.f / 60));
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
    timeline.clear(api, game.get());
    CHECK(!timeline.active() && !state().total && !state().replaying);
}
