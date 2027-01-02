#pragma once
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <Alpha/Json/Utf8.hpp>
#include <memory>
#include <type_traits>

namespace Alpha::Engine {
namespace detail {
// The runtime owns only two snapshots. Retain the completed ones during an explicit capture,
// in the same chronological order as FrameProfiler::history().
class FrameSamples {
public:
    struct Jobs {
        std::size_t workers{}, participants{}, grain{};
        bool adaptive{};
    };

private:
    using Profiler = Alpha::Engine::FrameProfiler;
    using Snapshot = Profiler::Snapshot;
    // Reserve the ring once, but only touch pages for completed frames.
    // count() exposes a slot after observe() constructs its snapshot.
    union Slot {
        Snapshot value;
        Slot() noexcept {}
    };
    static_assert(std::is_trivially_destructible_v<Snapshot>);
    std::unique_ptr<Slot[]> samples_;
    std::unique_ptr<JobTrace[]> timings_;
    std::uint64_t total_{};
    unsigned selected_{};
    unsigned hz_{60};
    bool armed_{};
    Jobs jobs_{};

public:
    // The scheduler already records its dispatch decision per calling thread.
    // Sample it between captures without adding counters to worker dispatch.
    void sampleJobs(const auto& pool) {
        const auto dispatch = pool.lastDispatch();
        jobs_ = {pool.workerCount(), dispatch.participants, dispatch.grain, pool.adaptive()};
    }
    const Jobs& jobs() const { return jobs_; }
    std::uint64_t total() const { return total_; }
    unsigned count() const { return unsigned(std::min<std::uint64_t>(total_, Profiler::window)); }
    unsigned selected() const { return selected_; }
    std::uint64_t number(unsigned index) const { return total_ - count() + 1 + index; }
    const Snapshot& operator[](unsigned index) const { return samples_[(number(index) - 1) % Profiler::window].value; }
    const JobTrace* timing(unsigned index) const {
        return timings_ ? &timings_[(number(index) - 1) % Profiler::window] : nullptr;
    }
    unsigned hz() const { return hz_; }
    float budget() const { return 1000.f / hz_; }
    bool armed() const { return armed_; }
    void arm(bool enabled) { armed_ = enabled; }
    void cycleBudget() { hz_ = hz_ == 30 ? 60 : hz_ == 60 ? 120 : hz_ == 120 ? 144 : 30; }

    void clear() {
        armed_ = false;
        total_ = selected_ = 0;
        jobs_ = {};
        timings_.reset();
    }
    void select(unsigned index) {
        selected_ = count() ? std::min(index, count() - 1) : 0;
        armed_ = false;
    }
    unsigned peak() const {
        unsigned index{};
        for (unsigned i = 1; i < count(); ++i)
            if ((*this)[i].ms > (*this)[index].ms) index = i;
        return index;
    }
    unsigned late() const {
        unsigned n{};
        for (unsigned i = 0; i < count(); ++i) n += (*this)[i].ms > budget();
        return n;
    }

    // Called between captures, even when a different dock tab is active.
    // Comparing the history cursor skips cancelled frames and repeated draws.
    bool observe(Profiler& profiler) {
        const auto& history = profiler.history();
        if (!history.count || history.next == total_ % Profiler::window) return false;
        if (!samples_) samples_ = std::make_unique<Slot[]>(Profiler::window);
        const auto& frame = profiler.latest();
        std::construct_at(&samples_[total_ % Profiler::window].value, frame);
        if (const auto* trace = profiler.jobTrace()) {
            if (!timings_) timings_ = std::make_unique<JobTrace[]>(Profiler::window);
            timings_[total_ % Profiler::window] = *trace;
        } else if (timings_) timings_[total_ % Profiler::window] = {};
        ++total_;
        selected_ = count() - 1;
        if (!armed_ || frame.ms <= budget()) return false;
        armed_ = false;
        profiler.record(false);
        return true;
    }
};

template<bool Allocations>
class FrameProfileData {
    using Profiler = Alpha::Engine::FrameProfiler;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Value = Alpha::Json::Value;

public:
    static std::string label(std::string_view input) {
        // A bounded profiling label may end inside a UTF-8 code point.
        std::string text;
        text.reserve(input.size());
        for (std::size_t i = 0; i < input.size();) {
            const auto first = i;
            if (static_cast<unsigned char>(input[i]) < 128) text += input[i++];
            else if (Json::consumeUtf8(input, i)) text.append(input.substr(first, i - first));
            else { text += "\xef\xbf\xbd"; ++i; }
        }
        return text;
    }
private:
    static Array series(const Profiler::History& history) {
        Array result;
        result.reserve(history.count);
        for (unsigned i = 0; i < history.count; ++i) result.emplace_back(history[i]);
        return result;
    }
    static Object cpu(const Profiler::Snapshot& frame, std::uint64_t number, const JobTrace* trace) {
        Array zones;
        zones.reserve(frame.count);
        for (const auto& item : frame.samples()) {
            Object zone{{"phase", label(item.phase)}, {"name", label(item.name)}, {"selfMs", item.ms}};
            if constexpr (Allocations) {
                zone["selfCalls"] = item.allocations.calls;
                zone["selfBytes"] = item.allocations.bytes;
            }
            zones.emplace_back(std::move(zone));
        }
        Object data{{"frame", number}, {"ms", frame.ms}, {"omitted", frame.dropped}, {"zones", std::move(zones)}};
        if (trace && (trace->batches || trace->waits)) {
            const auto& jobs = *trace;
            Array lanes;
            for (unsigned i = 0; i < jobs.lanes.size(); ++i) {
                const auto& lane = jobs.lanes[i];
                if (lane.blocks)
                    lanes.emplace_back(Object{{"index", i}, {"blocks", lane.blocks},
                        {"queueMs", lane.queueNs / 1.e6}, {"workMs", lane.workNs / 1.e6}});
            }
            data["timing"] = Object{{"batches", jobs.batches}, {"waits", jobs.waits},
                {"omitted", jobs.truncated ? 1 : 0}, {"dispatchMs", jobs.dispatchNs / 1.e6},
                {"idleWaitMs", jobs.idleWaitNs / 1.e6}, {"lanes", std::move(lanes)}};
        }
        if constexpr (Allocations) {
            data["allocationCalls"] = frame.allocations.calls;
            data["allocationBytes"] = frame.allocations.bytes;
            data["largestBytes"] = frame.largest;
            Array sizes;
            for (const auto& size : frame.sizes)
                sizes.emplace_back(Object{{"calls", size.calls}, {"bytes", size.bytes}});
            data["allocationSizes"] = std::move(sizes);
        }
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
            data["texturesBytes"] = video.textures;
            data["cachedTexturesBytes"] = video.cachedTextures;
            data["meshesBytes"] = video.meshes;
            data["targetsBytes"] = video.targets;
            if (video.poolBlocks) {
                data["poolReservedBytes"] = video.poolReserved;
                data["poolFreeBytes"] = video.poolFree;
                data["poolFragmentedBytes"] = video.poolFragmented;
            }
            if (video.streamingBudget) {
                data["streamedTexturesBytes"] = video.streamedTextures;
                data["streamedUploadsBytes"] = video.streamedUploads;
            }
            if (video.budget) {
                data["driverUsageBytes"] = video.usage;
                data["driverBudgetBytes"] = video.budget;
            }
        }
        return data;
    }
public:
    static Alpha::Engine::Result<Object> document(const FrameSamples& timeline, const Profiler& profiler,
                                                 std::string_view scope, std::string_view scene) {
        if (!timeline.count() || timeline.count() != profiler.history().count)
            return Alpha::Engine::fail("No complete capture to export");
        Array frames;
        frames.reserve(timeline.count());
        for (unsigned i = 0; i < timeline.count(); ++i)
            frames.emplace_back(cpu(timeline[i], timeline.number(i), timeline.timing(i)));
        const auto& history = profiler.history();
        Object result{
            {"schema", 1}, {"scope", scope}, {"scene", scene}, {"budgetHz", timeline.hz()}, {"overBudget", timeline.late()},
            {"selectedFrame", timeline.number(timeline.selected())}, {"peakFrame", timeline.number(timeline.peak())},
            {"p50Ms", history.percentile(50)}, {"p95Ms", history.p95()}, {"p99Ms", history.percentile(99)},
            {"frames", std::move(frames)}, {"gpu", gpu(profiler)}, {"memory", memory(profiler.memory())}};
        const auto& jobs = timeline.jobs();
        if (const auto& network = profiler.network(); network.active()) {
            const auto& m = network.latest();
            Array components;
            for (const auto& row : network.traffic.entries())
                components.emplace_back(Object{{"id", row.id}, {"name", label(row.name)},
                    {"sentBytes", row.sentBytes}, {"receivedBytes", row.receivedBytes}});
            result["network"] = Object{{"rttMs", series(profiler.latencyHistory())},
                {"sentKiBs", network.perSecond.sentKiB}, {"receivedKiBs", network.perSecond.receivedKiB},
                {"drops", m.simulatedDrops}, {"delayed", m.delayed}, {"gaps", m.gaps},
                {"retries", m.retries}, {"corrections", m.corrections}, {"replayed", m.replayed},
                {"sentBytes", m.sentBytes}, {"receivedBytes", m.receivedBytes},
                {"components", std::move(components)}};
        }
        if (jobs.workers) {
            Object data{{"workers", jobs.workers}, {"adaptive", jobs.adaptive}};
            if (jobs.grain) {
                data["participants"] = jobs.participants;
                data["grain"] = jobs.grain;
            }
            result["jobs"] = std::move(data);
        }
        return result;
    }
};
}

// Explicit opt-in capture for a standalone application. Stop and export
// between frames on the simulation thread. No socket or editor is required.
class FrameRecorder {
    FrameProfiler profiler_;
    detail::FrameSamples frames_;
public:
    FrameRecorder() { profiler_.record(true); }
    const FrameProfiler& profiler() const { return profiler_; }
    void traceJobs(bool enabled) { frames_.observe(profiler_); profiler_.traceJobs(enabled); }
    void reset() {
        profiler_.clear();
        frames_.clear();
        profiler_.record(true);
    }
    [[nodiscard]] auto frame(auto& runtime) {
        frames_.observe(profiler_);
        if constexpr (requires { runtime.jobs().lastDispatch(); runtime.jobs().workerCount(); runtime.jobs().adaptive(); })
            frames_.sampleJobs(runtime.jobs());
        return profiler_.frame(runtime);
    }
    void stop() {
        frames_.observe(profiler_);
        profiler_.record(false);
    }
    unsigned count() {
        frames_.observe(profiler_);
        return frames_.count();
    }
    // The runtime and diagnostics module can use different allocators. Do
    // not invent allocation values when the application has no hooks.
    [[nodiscard]] Result<std::string> json(std::string_view scope = "game", std::string_view scene = {}) {
        stop();
        auto data = detail::FrameProfileData<false>::document(frames_, profiler_, scope, scene);
        if (!data) return fail(data.error());
        return Json::Codec{}.serialize(std::move(*data));
    }
    [[nodiscard]] Status save(const std::filesystem::path& path,
                              std::string_view scope = "game", std::string_view scene = {}) {
        auto bytes = json(scope, scene);
        if (!bytes) return fail(bytes.error());
        return createDocumentFile(path, *bytes);
    }
};
}
#endif
