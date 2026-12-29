#include "Check.hpp"
#include <Alpha/Engine/SceneApplication.hpp>
#include <Alpha/Engine/Simulation.hpp>
#include <Alpha/Engine/DialogueInput.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#include <array>
#include <cmath>

using namespace Alpha::Engine;

namespace {
using namespace Alpha::Engine::Game;
#if ALPHA_PACKED_GAME
struct ScriptProbe {
    static constexpr auto type = "tests.ScriptProbe";
    unsigned state{};
    void Update(float dt) {
        CHECK(dt == 1.f / 60);
        ++state;
    }
};
#endif
struct Input {
    static inline GameInput value{};
    static inline unsigned reads{};
    GameInput read(Runtime&) { ++reads; return value; }
};
struct World {
    GameObject* actor{};
    unsigned steps{}, draws{}, taps{}, held{}, extra{};
    float displayed{};
    unsigned objectCount() const { return 1; }
    GameObject* object(Runtime&, unsigned) const { return actor; }
    unsigned revision() const { return 1; }
    Status start(Runtime& runtime) {
        auto player = runtime.createObject("actor");
        if (!player) return fail(player.error());
        actor = *player;
        return {};
    }
    Status update(Runtime&, float dt) {
        CHECK(dt == 1.f / 60);
        ++steps;
        return {};
    }
    Status draw(Runtime& runtime) {
        displayed = runtime.draw().pose(*actor).position.x;
        ++draws;
        return {};
    }
};
struct Settings {
    using Hud = UI::EmptyHud;
    static void audit(StateDigest& digest, Runtime&, World& world) { digest.add(world.extra); }
};
struct Walk {
    static constexpr auto phase = Game::Phase::Physics;
    Status update(Runtime&, World& world, float, const GameInput& input) {
        if (input.down(GameButton::Cross)) ++world.taps;
        if (input.held(GameButton::Right)) {
            ++world.held;
            world.actor->transform().position.x += 2;
        }
        return {};
    }
};
using App = RegisteredApplication<World, Input, Settings, SystemRegistry<Walk>>;

void replay(const char* exe) {
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, exe));
    App app;
    MUST(app.start(runtime));
    auto& sim = app.simulation();
    auto& world = app.scenes;
#if ALPHA_PACKED_GAME
    auto* script = MUST(world.actor->addComponent<ScriptProbe>());
#endif
    using Tape = std::array<InputReplay<GameInput,60>::Entry, 3>;
    Tape tape{};
    MUST(sim.replay.record(tape));
    constexpr float half = 1.f / 120;
    Input::value = {unsigned(GameButton::Right), unsigned(GameButton::Cross)};
    MUST(app.frame(runtime, half));
    CHECK(!world.steps && world.draws == 1);
#if ALPHA_PACKED_GAME
    CHECK(!script->state);
#endif
    Input::value.pressed = 0;
    MUST(app.frame(runtime, half * 2));
    CHECK(world.taps == 1 && world.held == 1 && world.displayed == 1);
    CHECK(world.actor->transform().position.x == 2 && !runtime.draw().interpolation());
    MUST(app.frame(runtime, half * 3));
    CHECK(world.taps == 1 && world.held == 3 && world.steps == 3 && world.draws == 3);
#if ALPHA_PACKED_GAME
    CHECK(script->state == 3);
#endif
    CHECK(sim.replay.recorded().size() == 3 && sim.clock().ticks() == 3);
    CHECK_ERROR(app.frame(runtime, half * 2));
    CHECK(world.steps == 3);
    unsigned char bytes[256]{};
    // Fixed archives preserve one tick of portable input without object pointers.
    auto size = MUST(saveFixed(bytes, sizeof(bytes), tape[0]));
    auto restored = tape[1];
    MUST(loadFixed(bytes, size, restored));
    CHECK(restored.commands.pressed == tape[0].commands.pressed && restored.state == tape[0].state);
    bytes[size-1] ^= 1;
    CHECK_ERROR(loadFixed(bytes, size, restored));

    sim.reset();
    CHECK_ERROR(sim.replay.play(tape, 30));
    CHECK_ERROR(sim.replay.play({}));
    MUST(sim.replay.play(tape));
    Input::value = {};
    const auto reads = Input::reads;
    world.actor->transform().position.x = 0;
    MUST(app.frame(runtime, 1.f / 20));
    CHECK(Input::reads == reads && world.taps == 2 && world.held == 6);
    CHECK(sim.replay.finished() && !sim.replay.mismatch());
    CHECK(world.displayed == 6 && world.steps == 6);
    MUST(app.frame(runtime, 1.f / 30));
    CHECK(world.steps == 6 && sim.clock().ticks() == 3);
#if ALPHA_PACKED_GAME
    CHECK(script->state == 6);
#endif
    sim.reset();
    world.actor->transform().position.x = 0;
    MUST(sim.replay.play(tape));
    MUST(app.frame(runtime, 1.f / 60));
    ++world.extra;
    CHECK_ERROR(app.frame(runtime, 1.f / 60));
    auto failure = sim.replay.mismatch();
    CHECK(failure.tick == 2 && failure.expected == tape[1].state && failure.expected != failure.actual);
    CHECK_ERROR(app.frame(runtime, 1.f / 60));
    CHECK(world.steps == 8 && !runtime.draw().interpolation());
}

void timing() {
    FixedClock<60,4> clock;
    unsigned steps{};
    auto count = [&](float dt) -> Status { CHECK(dt == 1.f/60); ++steps; return {}; };
    CHECK_ERROR(clock.advance(-1, count));
    CHECK_ERROR(clock.advance(__builtin_nanf(""), count));
    CHECK_ERROR(clock.advance(__builtin_inff(), count));
    MUST(clock.advance(0, count));
    CHECK(!steps);
    MUST(clock.advance(.25f, count));
    CHECK(steps == 4 && clock.ticks() == 4 && clock.dropped() == 11);
    for (unsigned hz : {20u, 30u, 60u, 120u, 144u, 240u}) {
        clock = {};
        for (unsigned i = 0; i < hz * 5; ++i) MUST(clock.advance(1.f / hz, count));
        CHECK(clock.ticks() == 300 && !clock.dropped());
    }
    UI::DialogueInput first{.use=true, .click=true, .number=4, .x=45, .y=26};
    first.mergeInput({.downMouse=true, .x=90, .y=35, .confirm=true});
    CHECK(first.confirm && first.click && first.x == 45 && first.number == 4);
    first.consumeEdges();
    CHECK(!first.confirm && !first.click && !first.use && first.number == -1 && first.downMouse);
}
}

int main(int, char** argv) {
    timing();
    replay(argv[0]);
}
