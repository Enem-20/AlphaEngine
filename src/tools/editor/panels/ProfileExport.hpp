#pragma once

#include "ProfileTimeline.hpp"
#include "../core/Utf8.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>

namespace Editor {
class ProfileExport {
    using Profiler = Alpha::Engine::FrameProfiler;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Value = Alpha::Json::Value;

    static std::string label(std::string_view input) {
        // A bounded profiling label may end inside a UTF-8 code point.
        std::string text;
        char32_t c{};
        while (!input.empty()) Utf8::append(text, Utf8::next(input, c) ? c : 0xfffd);
        return text;
    }
    static Array series(const Profiler::History& history) {
        Array result;
        result.reserve(history.count);
        for (unsigned i = 0; i < history.count; ++i) result.emplace_back(history[i]);
        return result;
    }
    static Object cpu(const Profiler::Snapshot& frame, std::uint64_t number) {
        Array zones;
        zones.reserve(frame.count);
        for (const auto& item : frame.samples()) {
            Object zone{{"phase", label(item.phase)}, {"name", label(item.name)}, {"selfMs", item.ms}};
#if ALPHA_PROFILE_ALLOCATIONS
            zone["selfCalls"] = item.allocations.calls;
            zone["selfBytes"] = item.allocations.bytes;
#endif
            zones.emplace_back(std::move(zone));
        }
        Object data{{"frame", number}, {"ms", frame.ms}, {"omitted", frame.dropped}, {"zones", std::move(zones)}};
#if ALPHA_PROFILE_ALLOCATIONS
        data["allocationCalls"] = frame.allocations.calls;
        data["allocationBytes"] = frame.allocations.bytes;
        data["largestBytes"] = frame.largest;
#endif
        return data;
    }
    static Object gpu(const Profiler& profiler) {
        using Alpha::Engine::GpuPass;
        const auto& history = profiler.gpuHistory();
        Object data{{"asynchronous", true}, {"timersUnavailable", profiler.gpuUnavailable()}, {"ms", series(history)}};
        if (history.count) {
            data["p95Ms"] = history.p95();
            data["p99Ms"] = history.percentile(99);
        }
        // Breakdown history restarts whenever only the total is available.
        if (profiler.gpuHistory(GpuPass::Setup).count) {
            constexpr const char* names[]{"setup", "shadow", "geometry", "lighting", "postProcess", "ui"};
            static_assert(std::size(names) == static_cast<unsigned>(GpuPass::Count));
            Object passes;
            for (unsigned i = 0; i < std::size(names); ++i)
                passes[names[i]] = series(profiler.gpuHistory(static_cast<GpuPass>(i)));
            data["passesMs"] = std::move(passes);
        }
        return data;
    }
    static Object memory(const Profiler::Memory& memory) {
        Object data{{"processRssMiB", series(memory.residentMiB)}};
        if (memory.process.peak) data["peakRssBytes"] = memory.process.peak;
        if (memory.hasGraphics) {
            const auto& video = memory.graphics;
            data["graphicsSource"] = video.budget ? "driver" : "tracked";
            data["graphicsMiB"] = series(memory.graphicsMiB);
            data["trackedBytes"] = video.tracked();
            if (video.budget) {
                data["driverUsageBytes"] = video.usage;
                data["driverBudgetBytes"] = video.budget;
            }
        }
        return data;
    }
public:
    static Alpha::Engine::Status save(const std::filesystem::path& path,
                                      const ProfileTimeline& timeline, const Profiler& profiler) {
        if (!timeline.count() || timeline.count() != profiler.history().count)
            return Alpha::Engine::fail("No complete capture to export");
        Array frames;
        frames.reserve(timeline.count());
        for (unsigned i = 0; i < timeline.count(); ++i) frames.emplace_back(cpu(timeline[i], timeline.number(i)));
        const auto& history = profiler.history();
        auto bytes = Alpha::Json::Codec{}.serialize(Object{
            {"schema", 1}, {"scope", "editor+play"}, {"budgetHz", timeline.hz()}, {"overBudget", timeline.late()},
            {"selectedFrame", timeline.number(timeline.selected())}, {"peakFrame", timeline.number(timeline.peak())},
            {"p50Ms", history.percentile(50)}, {"p95Ms", history.p95()}, {"p99Ms", history.percentile(99)},
            {"frames", std::move(frames)}, {"gpu", gpu(profiler)}, {"memory", memory(profiler.memory())}});
        if (!bytes) return Alpha::Engine::fail(bytes.error());
        return Alpha::Engine::createDocumentFile(path, *bytes);
    }
};
}
