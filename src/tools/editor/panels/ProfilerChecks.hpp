#pragma once

#include "ProfileExport.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <new>
#include <thread>

namespace Editor {
inline Alpha::Engine::Status checkProfileTimeline(const std::filesystem::path& output) {
    using namespace Alpha::Engine;
    struct Source {
        FrameProfiler* profiler_{};
        struct Services {
            RuntimeProfile channel;
            Services& device() { return *this; }
            RuntimeProfile* profile() { return &channel; }
        } services_;
    } source;
    ProfileTimeline timeline;
    FrameProfiler profiler;
    if (timeline.observe(profiler) || timeline.count() || ProfileExport::save(output, timeline, profiler))
        return fail("Empty timeline created a capture");
    profiler.record(true);
    for (unsigned i = 0; i < FrameProfiler::window + 2; ++i) {
        {
            auto frame = profiler.frame(source);
            auto zone = FrameProfiler::zone(source, "Tests", i == 2 ? "First" : "Other");
            FrameProfiler::allocation(100 + i);
            if (i == 0) {
                auto request = GpuProfile::request(&source.services_.channel.gpu);
                request.publishMemory({.textures = 1048576});
                request.publish(GpuTimings{.total = 2000000, .ns = {0, 0, 2000000}, .breakdown = true});
            }
        }
        timeline.observe(profiler);
        timeline.observe(profiler);
    }
    if (timeline.count() != FrameProfiler::window || timeline.number(0) != 3 ||
        std::string_view(timeline[0].entries[0].name) != "First" || timeline[0].allocations.bytes != 102)
        return fail("Timeline lost frame identity or duplicated a result after wrapping");
    for (unsigned i = 0; i < timeline.count(); ++i)
        if (timeline[i].ms != profiler.history()[i] || timeline[i].ms > timeline[timeline.peak()].ms)
            return fail("Timeline chart and selected snapshot disagree");
    timeline.cycleBudget();
    timeline.cycleBudget();
    timeline.arm(true);
    {
        auto frame = profiler.frame(source);
        // Truncated UTF-8 at the edge of a bounded label must still export.
        auto zone = FrameProfiler::zone(source, "Tests", std::string(54, 'x') + "Я");
        std::this_thread::sleep_for(std::chrono::milliseconds(9));
    }
    if (timeline.hz() != 144 || !timeline.observe(profiler) || timeline.armed() || profiler.recording() ||
        !timeline.late() || timeline.selected() + 1 != timeline.count())
        return fail("Frame budget trigger did not stop on the offending frame");
    timeline.select(0);
    if (auto status = ProfileExport::save(output, timeline, profiler); !status) return status;
    if (ProfileExport::save(output, timeline, profiler)) return fail("Profile export replaced an existing file");
    auto raw = readDocumentFile(output);
    std::error_code ec;
    std::filesystem::remove(output, ec);
    if (!raw || ec) return fail("Cannot verify profile export");
    auto data = Alpha::Json::Codec{}.parse(*raw);
    if (!data) return fail(data.error());
    auto length = [](const Alpha::Json::Value* value) {
        const auto* items = value ? value->getIf<Alpha::Json::Array>() : nullptr;
        return items ? items->size() : 0;
    };
    const auto* gpu = data->find("gpu");
    const auto* passes = gpu ? gpu->find("passesMs") : nullptr;
    const auto* memory = data->find("memory");
    const auto* selection = data->find("selectedFrame");
    if (!selection || *selection != Alpha::Json::Value(4) || length(data->find("frames")) != FrameProfiler::window ||
        !gpu || length(gpu->find("ms")) != 1 || !passes || length(passes->find("geometry")) != 1 ||
        !memory || length(memory->find("graphicsMiB")) != 1 || memory->find("driverUsageBytes"))
        return fail("Profile export lost selection or repeated asynchronous samples");
    timeline.clear();
    profiler.clear();
    if (timeline.count() || timeline.total() || timeline.selected() || timeline.hz() != 144)
        return fail("Clearing the timeline did not preserve the chosen budget");
    return {};
}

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
    const auto session = channel.begin(0, true);
    auto memoryRequest = GpuProfile::request(&channel);
    channel.finish();
    memoryRequest.publishMemory({.textures = 8192, .meshes = 123});
    channel.begin(session);
    auto memory = channel.takeMemory();
    if (!memory || memory->tracked() != 8315 || channel.takeMemory()) return fail("Lost delayed memory sample");
    auto skipped = GpuProfile::request(&channel);
    skipped.publishMemory({.textures = 1024});
    if (skipped.sampleMemory || channel.takeMemory()) return fail("GPU sampler ignored the capture cadence");
    channel.finish();
    channel.begin(0);
    memoryRequest.publishMemory({.usage = 100, .budget = 256});
    if (channel.takeMemory()) return fail("GPU memory sample leaked across sessions");
    channel.finish();
    FrameProfiler::Memory readings;
    readings.update(GpuMemory{.textures = 524288, .cachedTextures = 524288, .meshes = 2097152, .targets = 1048576});
    if (readings.graphicsMiB[0] != 4) return fail("Incorrect GPU resource sum");
    readings.update(GpuMemory{.usage = 10485760, .budget = 33554432, .textures = 1048576});
    if (readings.graphicsMiB.count != 1 || readings.graphicsMiB[0] != 10)
        return fail("Mixed driver estimate with tracked resources");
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
    const auto& rss = profiler.memory().process;
    if (rss.peak < rss.resident || profiler.memory().residentMiB.count != unsigned(rss.resident != 0))
        return fail("Invalid RSS sample");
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
        profiler.gpuHistory().count || profiler.memory().residentMiB.count || profiler.memory().hasGraphics ||
        !profiler.recording())
        return fail("Clearing the profiler changed the recording state");
    return {};
}
}
