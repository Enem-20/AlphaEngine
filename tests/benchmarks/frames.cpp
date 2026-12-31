// A repeatable CPU workload. Rendering and presentation are deliberately out of scope.
#include <Alpha/Engine/Runtime.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace {
using namespace Alpha::Engine;
using Clock = std::chrono::steady_clock;
constexpr unsigned objects = 100000, warmup = 40, frames = 300;
struct Velocity {
    static constexpr auto type = "benchmark.Velocity";
    float dx{.25f}, dy{-.5f};
};

Status run() {
    auto game = Runtime::create({.workers = 1, .headless = true});
    if (!game) return fail(game.error());
    for (unsigned i = 0; i < objects; ++i) {
        auto actor = game->createObject("walker");
        if (!actor) return fail(actor.error());
        if (auto v = (*actor)->addComponent<Velocity>(); !v) return fail(v.error());
    }
    std::array<double, frames> elapsed{};
    for (unsigned frame = 0; frame < warmup + frames; ++frame) {
        const auto start = Clock::now();
        auto tick = game->tick(1.f / 60, true, [&] {
            game->each<Transform, const Velocity>([](Transform& t, const Velocity& v) {
                t.position.x += v.dx;
                t.position.y += v.dy;
            });
        });
        if (!tick) return tick;
        if (frame >= warmup)
            elapsed[frame - warmup] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    unsigned correct{};
    game->each<const Transform>([&](const Transform& t) {
        if (t.position.x == .25f * (warmup + frames) && t.position.y == -.5f * (warmup + frames)) ++correct;
    });
    if (correct != objects) return fail("Incorrect final position or object count");
    std::ranges::sort(elapsed);
    auto percentile = [&](unsigned p) { return elapsed[(frames * p - 1) / 100]; };
    std::printf("objects=%u warmup=%u frames=%u p50_us=%.3f p95_us=%.3f p99_us=%.3f\n",
                objects, warmup, frames, percentile(50), percentile(95), percentile(99));
    return {};
}
}

int main() {
    if (auto result = run(); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
