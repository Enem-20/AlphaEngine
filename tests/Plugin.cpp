#include "Probe.hpp"
#include <Alpha/Engine/Script.hpp>
#include <atomic>
#include <thread>

using namespace Alpha::Engine;

namespace {
std::thread::id owner;
std::atomic_int work;

struct Counter {
    static Probe& probe(const ScriptContext& ctx) { return *ctx.gameObject().get<Probe>(); }
    void Awake(ScriptContext& ctx) { ++probe(ctx).awake; }
    void Start(ScriptContext& ctx) { ++probe(ctx).started; }
    void OnEnable(ScriptContext& ctx) { ++probe(ctx).enabled; }
    void OnDisable(ScriptContext& ctx) { ++probe(ctx).disabled; }
    void OnDestroy(ScriptContext& ctx) { ++probe(ctx).destroyed; }
    void Update(ScriptContext& ctx, float dt) {
        if (ctx.argument() != "keep" || std::this_thread::get_id() == owner) return;
        ++probe(ctx).updates;
        ctx.transform().position.x += dt * VERSION_ID;
    }
};

struct Journey {
    static constexpr auto type = "Test.Journey.v1";
    int starts{};
    std::vector<std::string> steps;
};

struct Walker {
    Journey state;
    void Start() { ++state.starts; }
    void Update(ScriptContext& ctx, float) {
        state.steps.emplace_back(ctx.argument());
        ctx.transform().position = {float(state.steps.size()), float(state.starts), float(VERSION_ID)};
        if (state.steps.front() != ctx.argument()) ctx.transform().position.x = -1;
    }
};

void before(void* state, float dt) noexcept {
    work = 0;
    auto* host = static_cast<const Host*>(state);
    if (std::this_thread::get_id() != owner) {
        auto jobs = host->jobs.parallelFor(37, [dt](std::size_t i) noexcept -> Status {
            ++work;
            if (dt == 42 && i == 7) return fail("Nested plugin failure");
            return {};
        }, 3);
        if (!jobs) host->reportError(host->context, jobs.error().c_str());
    }
}

void process(void*, Object* object, float) noexcept {
    auto* p = object->get<Probe>();
    if (!p) return;
    p->process += VERSION_ID;
    p->nested = work.load();
}

void* create(const Host* host) noexcept {
    owner = std::this_thread::get_id();
    return const_cast<Host*>(host);
}

constexpr Behaviour descriptor() {
    auto value = script<Counter>("Counter");
#if VERSION_ID == 3
    value.create = [](const Host*, const char*) noexcept -> void* { return nullptr; };
#endif
    return value;
}
}

ALPHA_MODULE const Module* alphaModule() noexcept {
    static constexpr ProbeService probe{[]() noexcept { return VERSION_ID; }};
    static constexpr Behaviour behaviours[]{descriptor(), script<Walker>("Walker")};
    static const Module api{
        .abi = VERSION_ID == 4 ? ModuleABI + 1 : ModuleABI,
        .name = "CounterModule",
        .create = create,
        .destroy = [](void*) noexcept {},
        .update = before,
        .behaviours = behaviours,
        .behaviourCount = std::size(behaviours),
        .process = process,
        .services = exportServices<probe>
    };
    return &api;
}
