#include "Check.hpp"
#include <Alpha/Engine/Authoring/SimulationBinding.hpp>
#include <Alpha/Engine/Authoring/SimulationTimeline.hpp>
#include <Alpha/Engine/Simulation.hpp>
#include <Alpha/Engine/SimulationRandom.hpp>
#include <Alpha/Engine/PlayerPorts.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;

namespace {
struct GameState {
    Game::FixedSimulation<GameInput, 60> sim;
    Game::SimulationRandom random;
    void simulationSeed(unsigned seed) { random = Game::SimulationRandom(seed); }
    unsigned ticks{}, score{};
    auto& simulation() { return sim; }
    Status advanceSimulation(Runtime& runtime, float dt) {
        return sim.advance(runtime, *this, dt, [] { return GameInput{unsigned(GameButton::Right)}; },
            [&](float, const GameInput& pad) -> Status {
                ++ticks;
                random.next();
                score += pad.held(GameButton::Right);
                return {};
            }, [&](auto& digest) { digest.add(score); random.auditSimulation(digest); });
    }
};
struct Adapter {
    static GameState& debugGame(void* data) { return *static_cast<GameState*>(data); }
    struct PanelScope { explicit PanelScope(void*) {} };
    static void* panels(void*) { return nullptr; }
};
struct Unsupported { static int& debugGame(void* data) { return *static_cast<int*>(data); } };

void checkPorts(const std::filesystem::path& path) {
    struct Pad {
        Controls2D motion{};
        bool pressed{};
    };
    struct Commands {
        PlayerPorts<Pad> players;
        int scene{-1};
    };
    using Replay = Game::InputReplay<Commands, 60>;
    using Archive = SimulationArchive<Replay, 4>;
    std::vector<Replay::Entry> entries(2);
    auto& first = entries.front();
    CHECK(first.commands.players.restoreReplay({{0, {{{1, -1}}, false}}, {5, {{{0, .75f}}, true}}}));
    first.commands.scene = 3;
    first.input = {0x1234, 0x0800};
    first.state = 99;
    first.audit.position = 71;
    MUST(Archive::save(path, "Arena", &entries, 2, 0));
    auto loaded = MUST(Archive::load(path, "Arena"));
    CHECK(loaded.ticks == 2 && loaded.seed == 0);
    auto legacy = MUST(readSaveFile(path));
    legacy[12] = '\1';
    legacy.erase(21, 4);
    MUST(writeSaveFile(path, legacy));
    CHECK(MUST(Archive::load(path, "Arena")).seed == 1);
    auto& copy = *static_cast<std::vector<Replay::Entry>*>(loaded.tape.get());
    CHECK(copy.size() == 2 && copy.front().commands.scene == 3);
    CHECK(copy.front().input.buttons == 0x1234 && copy.front().input.pressed == 0x0800);
    CHECK(copy.front().audit.position == 71 && copy.front().state == 99);
    CHECK(copy.front().commands.players.forPlayer(0).motion.direction.x == 1);
    CHECK(copy.front().commands.players.forPlayer(5).motion.direction.y == .75f);
    CHECK(copy.front().commands.players.forPlayer(5).pressed);
    CHECK(!copy.back().commands.players.forPlayer(5).pressed);
    using DifferentRate = SimulationArchive<Game::InputReplay<Commands, 30>, 4>;
    using DifferentLayout = SimulationArchive<Game::InputReplay<GameInput, 60>, 4>;
    using TooShort = SimulationArchive<Replay, 1>;
    CHECK_ERROR(DifferentRate::load(path, "Arena"));
    CHECK_ERROR(DifferentLayout::load(path, "Arena"));
    CHECK_ERROR(TooShort::load(path, "Arena"));
    CHECK_ERROR(Archive::save(path, "Arena", &entries, 3));
}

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
    static_assert(sizeof(Game::SimulationRandom) == 4);
    static_assert(Game::SimulationRandom(1).next() == 270369u);
    static_assert(Game::SimulationRandom(0).next() == 270369u);
    static_assert(Game::SimulationRandom::stream(1, 2).state() != Game::SimulationRandom::stream(1, 3).state());
    Game::SimulationRandom random(123);
    CHECK(!random.below(0) && !random.below(1) && random.state() == 123);
    for (unsigned i = 1; i < 256; ++i) CHECK(random.below(i) < i);
    checkPlayRate();
    const auto dir = std::filesystem::temp_directory_path() /
        ("AlphaReplay-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(std::filesystem::create_directory(dir));
    const auto path = dir / "session.areplay";
    checkPorts(path);
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    SimulationTimeline timeline;
    auto game = std::make_unique<GameState>();
    CHECK_ERROR(timeline.record(timeline.info(simulationBinding<Unsupported>(), game.get())));
    const auto api = simulationBinding<Adapter>();
    auto state = [&] { return timeline.info(api, game.get()); };
    unsigned restarts{};
    bool paused = true, step = true;
    auto prepare = [&] {
        MUST(timeline.prepare(api, game, runtime, paused, step, [&](unsigned seed) -> Status {
            ++restarts;
            game = std::make_unique<GameState>();
            api.seed(game.get(), seed);
            return {};
        }));
    };
    CHECK_ERROR(timeline.replay(state()));
    MUST(timeline.record(state(), ~0u));
    CHECK(timeline.active() && !restarts);
    prepare();
    CHECK(!paused && !step && state().recording && state().capacity == 3600);
    CHECK(state().seed == ~0u && game->random.state() == ~0u);
    PlayRate rate;
    CHECK(rate.select(2));
    for (int i=0; i<160; ++i)
        MUST(game->advanceSimulation(runtime, rate.delta(1.f / 60, paused, step, state().hz)));
    CHECK(state().total == 80 && game->score == 80);
    MUST(timeline.save(api, game.get(), path, "Arena"));
    CHECK_ERROR(timeline.load(api, game.get(), path, "Other"));
    CHECK(state().recording && state().total == 80);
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
    // Load after releasing the in-memory recording. The live game must not
    // change until the next frame boundary, including on a failed load.
    MUST(timeline.load(api, game.get(), path, "Arena"));
    CHECK(timeline.active() && !state().replaying && !state().total);
    prepare();
    CHECK(restarts == 5 && !paused && state().replaying && state().total == 80);
    CHECK(state().seed == ~0u && game->random.state() == ~0u);
    MUST(timeline.seek(state(), 80));
    while (state().seeking) prepare();
    CHECK(!state().mismatch && state().atEnd() && game->score == 80);
    const auto bytes = MUST(readSaveFile(path));
    for (const auto& damaged : {bytes.substr(0, 3), bytes.substr(0, bytes.size()-1), bytes + "!"}) {
        MUST(writeSaveFile(path, damaged));
        CHECK_ERROR(timeline.load(api, game.get(), path, "Arena"));
        CHECK(state().replaying && state().tick == 80 && !state().mismatch);
    }
    auto damaged = MUST(readDocumentFile(path));
    damaged.back() ^= 1;
    MUST(writeDocumentFile(path, damaged));
    CHECK_ERROR(timeline.load(api, game.get(), path, "Arena"));
    timeline.clear(api, game.get());
    CHECK(std::filesystem::remove(path));
    CHECK(std::filesystem::remove(dir));
}
