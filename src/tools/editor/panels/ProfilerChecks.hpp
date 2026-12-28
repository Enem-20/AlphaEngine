#pragma once

#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <new>

namespace Editor {
inline Alpha::Engine::Status checkProfiler(Alpha::Engine::Runtime& runtime) {
    using namespace Alpha::Engine;
    GpuProfile channel;
    const auto first = channel.begin(0);
    const auto pending = GpuProfile::request(&channel);
    if (channel.finish() || GpuProfile::request(&channel)) return fail("GPU timer active outside capture");
    pending.publish(1250000);
    channel.begin(first);
    if (channel.finish() != 1250000) return fail("GPU timer lost delayed result");
    channel.begin(0);
    pending.publish(2000000);
    if (channel.finish()) return fail("GPU sample leaked from previous session");
    FrameProfiler::History times;
    if (times.p95() != 0) return fail("Empty profiler history reported a duration");
    for (unsigned i = 1; i <= FrameProfiler::window; ++i) times.push(float(i));
    if (times.p95() != 114 || times.percentile(50) != 60 || times.percentile(99) != 119 || times[0] != 1)
        return fail("Profiler percentile is not the nearest rank");
    times.push(121);
    if (times.count != 120 || times[0] != 2 || times[119] != 121 || times.p95() != 115)
        return fail("Profiler history did not evict the oldest frame");
    FrameProfiler profiler;
    auto capture = [&] {
        auto frame = profiler.frame(runtime, 1048576);
        auto outer = FrameProfiler::zone(runtime, "Simulation", "Update");
#if ALPHA_PROFILE_ALLOCATIONS
        ::operator delete(::operator new(31));
#else
        FrameProfiler::allocation(31);
#endif
        char name[] = "Movement";
        auto inner = FrameProfiler::zone(runtime, "Physics", name);
#if ALPHA_PROFILE_ALLOCATIONS
        auto* payload = ::operator new[](512, std::align_val_t(64), std::nothrow);
        ::operator delete[](payload, std::align_val_t(64));
#else
        FrameProfiler::allocation(512);
#endif
        name[0] = 'X';
    };
    capture();
    if (profiler.history().count) return fail("Profiler recorded without opt-in");
    profiler.record(true);
    capture();
    const auto& result = profiler.latest();
    if (result.sizes[0].calls < 1 || result.sizes[2].bytes < 512 || result.largest < 512)
        return fail("Missing allocation sizes");
    if (result.count != 2 || result.dropped || result.peakResidentBytes != 1048576 ||
        std::string_view(result.entries[1].name) != "Movement" || std::string_view(result.entries[1].phase) != "Physics" ||
        result.entries[0].ms < 0 || result.entries[1].ms < 0 ||
        result.entries[0].ms + result.entries[1].ms > result.ms + .001f)
        return fail("Profiler lost nested timings, memory or module names");
    if (result.allocations.calls != 2 || result.allocations.bytes != 543 ||
        result.entries[0].allocations.bytes != 31 || result.entries[1].allocations.bytes != 512 ||
        profiler.allocationHistory().p95() != 543.f / 1024 || profiler.systemHistory(1).p95() != result.entries[1].ms)
        return fail("Profiler assigned nested C++ allocations or system timings incorrectly");
    profiler.record(false);
    capture();
    if (profiler.history().count != 1) return fail("Paused profiler changed the history");
    profiler.record(true);
    {
        auto frame = profiler.frame(runtime);
        for (unsigned i = 0; i < FrameProfiler::limit + 3; ++i) {
            auto item = FrameProfiler::zone(runtime, "Input", "Overflow");
        }
    }
    if (profiler.latest().count != FrameProfiler::limit || profiler.latest().dropped != 3)
        return fail("Profiler lost the count of omitted samples");
    if (profiler.systemHistory(1).count != 1 || profiler.latest().allocations.calls)
        return fail("Profiler did not reset system history or frame allocations");
    {
        auto frame = profiler.frame(runtime);
        profiler.clear();
    }
    if (profiler.history().count || profiler.latest().count || profiler.allocationHistory().count ||
        profiler.gpuHistory().count || !profiler.recording())
        return fail("Clearing the profiler changed the recording state");
    return {};
}
}
