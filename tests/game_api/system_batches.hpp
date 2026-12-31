#pragma once

namespace system_batches {
using namespace Alpha::Engine;
using namespace scene_systems;

struct Tick {
    struct Resource { int n{}; };
    static Status update(float dt, Resource& tick) {
        CHECK(dt == .01f);
        ++tick.n;
        return {};
    }
};
template<int Scale>
struct Sample {
    struct Resource { int value{}; };
    static Status update(float, const Tick::Resource& tick, Resource& output) {
        output.value = tick.n * Scale;
        return {};
    }
};
using Left = Sample<2>;
using Right = Sample<3>;

struct Sum {
    using After = Game::After<Left, Right>;
    Status update(Runtime&, Scenes& scenes, float, const Left::Resource& a, const Right::Resource& b) {
        scenes.calls += std::to_string(a.value + b.value);
        return {};
    }
};
struct Barrier {
    using After = Game::After<Left>;
    using Resource = Target;
    static Status update(float, Resource&) { return {}; }
};
struct Missing : Barrier { using After = Game::After<Motion>; };
struct Cycle : Barrier { using After = Game::After<Cycle>; };
struct TooEarly : Barrier { static constexpr int order = -1; };
struct OtherPhase : Sample<5> { static constexpr auto phase = Game::Phase::Camera; };
struct ByValue {
    static Status update(float, Tick::Resource);
};

using Registry = Game::SystemRegistry<Sum, Tick, Left, Right>;
static_assert(Registry::valid<Scenes, Input>);
static_assert(std::same_as<Registry::Pipeline, Game::SystemPipeline<Tick, Left, Right, Sum>>);
static_assert(!Registered<Tick, Missing> && !Registered<Cycle>);
static_assert(!Registered<Tick, Left, TooEarly> && !Registered<Tick, ByValue>);
static_assert(!Registered<Left, Right>);
static_assert(Game::scene_detail::independent<Left, Right>());
static_assert(!Game::scene_detail::independent<Left, Tick>());
static_assert(!Game::scene_detail::independent<Tick, Left>());
static_assert(!Game::scene_detail::independent<Tick, Tick>());
static_assert(!Game::scene_detail::independent<Left, Barrier>());
static_assert(!Game::scene_detail::independent<Left, OtherPhase>());
static_assert(!Game::scene_detail::independent<Motion, Left>());

template<int N>
struct Failing {
    struct Resource { unsigned calls{}; };
    static Status update(float, Resource& data) {
        ++data.calls;
        return fail(N == 1 ? "first" : "second");
    }
};

inline void check(Runtime& runtime) {
    Scenes scenes;
    Registry::Pipeline pipeline;
    MUST(pipeline.sync(runtime, scenes));
    FrameProfiler profiler;
    profiler.record(true);
    {
        auto capture = profiler.frame(runtime);
        MUST(pipeline.update(runtime, scenes, .01f, Input::Command{}));
    }
    CHECK(runtime.jobs().lastDispatch().participants == 2);
    const auto events = profiler.latest().samples();
    CHECK(events.size() == 3 && std::string_view(events[1].name) == "Parallel systems");
    MUST(pipeline.update(runtime, scenes, .01f, Input::Command{}));
    CHECK(scenes.calls == "510");

    Game::SystemPipeline<Failing<1>, Failing<2>, Motion> faults;
    MUST(faults.sync(runtime, scenes));
    scenes.calls.clear();
    auto result = faults.update(runtime, scenes, .01f, Input::Command{3});
    CHECK(!result && result.error() == "first" && scenes.calls.empty());
    faults.reset();

    // A replacement scene must not run the rest of the previous session's batch plan.
    Game::SystemPipeline<Motion, Tick, Left, Right, Sum> reload;
    MUST(reload.sync(runtime, scenes));
    scenes.calls.clear();
    scenes.reload = true;
    MUST(reload.update(runtime, scenes, .01f, Input::Command{3}));
    CHECK(scenes.calls == "move spawn ");
}
}
