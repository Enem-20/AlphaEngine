#pragma once

#if !ALPHA_PS1
#include <Alpha/Contracts/Transform.hpp>
#include <chrono>
#include <cstdint>

namespace Alpha::Engine {
// An optional sink attached to one frame. Callbacks borrow their arguments
// only during the call, so no pointer into an unloadable module escapes.
struct WorldProfile {
    struct Region {
        unsigned id{};
        Vec3 center{};
        unsigned chunk{}, ram{}, vram{}, state{}, count{};
        bool resident{}, pending{}, prepared{};
    };
    struct Resources {
        bool flat{};
        unsigned total{}, resident{}, prepared{}, stream{}, budget{};
        unsigned ram{}, vram{}, peakRam{}, peakVram{};
        float side{};
        unsigned activeState{}, history{}, stateBudget{};
    };
    struct Cost {
        std::uint64_t id{};
        double micros{};
        unsigned triangles{};
        int lod{-1};
    };
    void* context{};
    void (*resources)(void*, const Resources&){};
    void (*region)(void*, const Region&){};
    // Timings from independent renderer workers may arrive concurrently.
    void (*object)(void*, const Cost&){};

    void report(const Cost& cost) const {
        if (object && cost.id) object(context, cost);
    }
    void trace(const auto& world, const auto& plan) const {
        const auto stream = world.usage();
        const auto assets = world.assetUsage();
        float side{};
        world.each([&](unsigned, const auto& chunk) { side = chunk.pitch() * chunk.side(); });
        if (resources) {
            Resources totals{plan.flat, unsigned(plan.regions.size()), stream.resident,
                stream.prepared, stream.used, stream.budget, assets.ram, assets.vram, assets.peakRam, assets.peakVram, side};
            if constexpr (requires { world.stateUsage(); }) {
                const auto state = world.stateUsage();
                totals.activeState = state.active;
                totals.history = state.history;
                totals.stateBudget = state.budget;
            }
            resources(context, totals);
        }
        if (region)
            for (unsigned i = 0; i < plan.regions.size(); ++i) {
                const auto item = world.regionUsage(i);
                region(context, {i, plan.regions[i].center, item.chunk, item.assets, item.vram, item.state,
                                 item.objects, item.resident, item.pending, item.prepared});
            }
    }
    // Time only the measured work, excluding emission and cross-worker synchronization.
    void measure(std::uint64_t id, auto&& work) const {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        work();
        report({id, std::chrono::duration<double, std::micro>(Clock::now() - start).count()});
    }
};
}
#endif
