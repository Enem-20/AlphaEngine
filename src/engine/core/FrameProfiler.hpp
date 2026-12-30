#pragma once
#if !ALPHA_PS1

#include <Alpha/Contracts/GpuProfile.hpp>
#include <Alpha/Engine/Export.hpp>
#include <Alpha/Engine/NetworkProfile.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Alpha::Engine {
struct ProcessMemory { std::uint64_t resident{}, peak{}; };
[[nodiscard]] ALPHA_API ProcessMemory processMemory() noexcept;

class FrameProfiler;
struct RuntimeProfile {
    GpuProfile gpu;
    FrameProfiler* profiler_{};
};

class FrameProfiler {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static float milliseconds(Clock::duration elapsed) {
        return std::chrono::duration<float, std::milli>(elapsed).count();
    }

public:
    static constexpr unsigned window = 120, limit = 96;
    struct History {
        std::array<float, window> times{};
        unsigned count{}, next{};
        void push(float ms) {
            times[next] = ms;
            next = (next + 1) % window;
            if (count < window) ++count;
        }
        float operator[](unsigned i) const { return times[(next + window - count + i) % window]; }
        float percentile(unsigned percent) const {
            if (!count) return 0;
            auto sorted = times;
            auto rank = sorted.begin() + (count * std::clamp(percent, 1u, 100u) - 1) / 100;
            std::nth_element(sorted.begin(), rank, sorted.begin() + count);
            return *rank;
        }
        float p95() const { return percentile(95); }
    };
    struct Memory {
        ProcessMemory process;
        GpuMemory graphics;
        History residentMiB, graphicsMiB;
        bool hasGraphics{};
        void update(ProcessMemory value) {
            process = value;
            if (value.resident) residentMiB.push(float(value.resident / 1048576.));
        }
        void update(GpuMemory value) {
            // A backend change must not turn the asset cache chart into a driver usage chart.
            if (bool(value.budget) != bool(graphics.budget)) graphicsMiB = {};
            graphics = value;
            hasGraphics = true;
            graphicsMiB.push(float((value.budget ? value.usage : value.tracked()) / 1048576.));
        }
    };
    struct Allocations {
        std::uint64_t calls{}, bytes{};
        Allocations operator-(Allocations other) const {
            return {calls - other.calls, bytes - other.bytes};
        }
    };
    struct Sample {
        char phase[16]{}, name[56]{};
        float ms{};
        Allocations allocations{};
    };
    struct Snapshot {
        static constexpr std::size_t limits[]{64, 256, 1024, 4096, 65536};
        std::array<Allocations, std::size(limits)+1> sizes{};
        std::size_t largest{};
        std::array<Sample, limit> entries{};
        unsigned count{}, dropped{};
        float ms{};
        std::uint64_t peakResidentBytes{};
        Allocations allocations{};
        std::span<const Sample> samples() const { return {entries.data(), count}; }
    };

private:
    class Zone;
    static inline thread_local FrameProfiler* tracking_{};
    Zone* active_{};
    Snapshot frames_[2];
    Memory memory_;
    Time nextMemory_{};
    History history_, gpuHistory_, allocationHistory_;
    std::array<History, static_cast<unsigned>(GpuPass::Count)> gpuPasses_{};
    std::array<History, limit> systemHistory_{};
    unsigned current_{};
    std::uint32_t session_{};
    bool recording_{}, capturing_{}, cancelled_{}, unavailable_{};
    Net::Profile network_;
    std::optional<Net::Metrics> pendingNetwork_;
    Net::Traffic pendingTraffic_;
    History latency_;
    Snapshot& pending() { return frames_[1 - current_]; }

    template<std::size_t N>
    static void copy(char (&out)[N], std::string_view name) {
        const auto size = std::min(N - 1, name.size());
        name.copy(out, size);
        out[size] = 0;
    }
    class Zone {
        FrameProfiler* profiler_;
        Zone* parent_{};
        Sample* sample_{};
        Time start_{};
        Clock::duration children_{};
        FrameProfiler* previous_{};
        Allocations startAllocations_{}, childAllocations_{};

    public:
        Zone(FrameProfiler* profiler, std::string_view phase, std::string_view name) : profiler_(profiler) {
            if (!profiler_) return;
            auto& snapshot = profiler_->pending();
            if (snapshot.count == limit) {
                ++snapshot.dropped;
                profiler_ = nullptr;
                return;
            }
            sample_ = &snapshot.entries[snapshot.count++];
            copy(sample_->phase, phase);
            copy(sample_->name, name);
            parent_ = profiler_->active_;
            profiler_->active_ = this;
            previous_ = tracking_;
            tracking_ = profiler_;
            startAllocations_ = snapshot.allocations;
            start_ = Clock::now();
        }
        Zone(const Zone&) = delete;
        ~Zone() { finish(); }
        void finish() {
            if (!profiler_) return;
            const auto elapsed = Clock::now() - start_;
            sample_->ms = milliseconds(elapsed - children_);
            const auto total = profiler_->pending().allocations - startAllocations_;
            sample_->allocations = total - childAllocations_;
            if (parent_) {
                parent_->children_ += elapsed;
                parent_->childAllocations_.calls += total.calls;
                parent_->childAllocations_.bytes += total.bytes;
            }
            tracking_ = previous_;
            profiler_->active_ = parent_;
            profiler_ = nullptr;
        }
    };
    class Capture {
        FrameProfiler*& slot_;
        FrameProfiler* profiler_{};
        FrameProfiler* previous_{};
        RuntimeProfile* device_{};
        Time start_{};
        std::optional<ProcessMemory> process_;

    public:
        Capture(auto& runtime, FrameProfiler& profiler, std::uint64_t peak) : slot_(runtime.profiler_) {
            if (!profiler.recording_ || profiler.capturing_ || slot_) return;
            auto& next = profiler.pending();
            profiler.pendingNetwork_.reset();
            profiler.pendingTraffic_.clear();
            next.count = next.dropped = 0;
            if (Clock::now() >= profiler.nextMemory_) {
                process_ = processMemory();
                process_->peak = std::max(process_->peak, profiler.memory_.process.peak);
            }
            next.peakResidentBytes = peak ? peak : process_ ? process_->peak : profiler.memory_.process.peak;
            next.allocations = {};
            next.sizes = {};
            next.largest = 0;
            if constexpr (requires { runtime.services_.device().profile(); })
                device_ = runtime.services_.device().profile();
            if (device_) {
                device_->profiler_ = &profiler;
                profiler.session_ = device_->gpu.begin(profiler.session_, process_.has_value());
            }
            previous_ = tracking_;
            tracking_ = &profiler;
            profiler.cancelled_ = false;
            profiler.capturing_ = true;
            slot_ = profiler_ = &profiler;
            start_ = Clock::now();
        }
        Capture(const Capture&) = delete;
        ~Capture() {
            if (!profiler_) return;
            tracking_ = previous_;
            slot_ = nullptr;
            profiler_->capturing_ = false;
            if (device_) {
                device_->profiler_ = nullptr;
                if (const auto usage = device_->gpu.takeMemory(); usage && profiler_->recording_ && !profiler_->cancelled_)
                    profiler_->memory_.update(*usage);
                auto gpu = device_->gpu.finishTimings();
                if (gpu && profiler_->recording_ && !profiler_->cancelled_) {
                    profiler_->unavailable_ = gpu->total == GpuProfile::unavailable;
                    if (!profiler_->unavailable_) profiler_->gpuHistory_.push(gpu->total / 1000000.f);
                    if (gpu->breakdown && !profiler_->unavailable_) {
                        for (unsigned i = 0; i < gpu->ns.size(); ++i)
                            profiler_->gpuPasses_[i].push(gpu->ns[i] / 1000000.f);
                    } else if (profiler_->gpuPasses_.front().count) profiler_->gpuPasses_ = {};
                }
            }
            if (!profiler_->recording_ || profiler_->cancelled_) return;
            auto& next = profiler_->pending();
            const auto now = Clock::now();
            next.ms = milliseconds(now - start_);
            if (const auto& sample = profiler_->pendingNetwork_) {
                const auto previous = profiler_->network_.latest().rttSamples;
                const bool restart = profiler_->network_.sample(*sample, now);
                profiler_->network_.traffic.merge(profiler_->pendingTraffic_);
                if (restart) profiler_->latency_ = {};
                if (sample->rttSamples && (restart || sample->rttSamples != previous))
                    profiler_->latency_.push(sample->rttMs);
            } else if (profiler_->network_.active()) {
                profiler_->network_.expire(now);
                if (!profiler_->network_.active()) profiler_->latency_ = {};
            }
            if (process_) {
                profiler_->memory_.update(*process_);
                profiler_->nextMemory_ = start_ + std::chrono::milliseconds(250);
            }
            profiler_->history_.push(next.ms);
            profiler_->allocationHistory_.push(next.allocations.bytes / 1024.f);
            const auto& prior = profiler_->latest();
            for (unsigned i = 0; i < next.count; ++i) {
                const auto& item = next.entries[i];
                auto& times = profiler_->systemHistory_[i];
                if (i >= prior.count || std::string_view(item.phase) != prior.entries[i].phase ||
                    std::string_view(item.name) != prior.entries[i].name) times = {};
                times.push(item.ms);
            }
            profiler_->current_ = 1 - profiler_->current_;
        }
    };

public:
    FrameProfiler() = default;
    FrameProfiler(const FrameProfiler&) = delete;
    bool recording() const { return recording_; }
    void record(bool enabled) {
        if (!enabled) { session_ = 0; nextMemory_ = {}; }
        recording_ = enabled;
    }
    void clear() {
        session_ = 0;
        cancelled_ = capturing_;
        unavailable_ = false;
        memory_ = {};
        network_ = {};
        latency_ = {};
        nextMemory_ = {};
        gpuHistory_ = {};
        gpuPasses_ = {};
        allocationHistory_ = {};
        history_ = {};
        frames_[current_] = {};
    }
    const Memory& memory() const { return memory_; }
    const Net::Profile& network() const { return network_; }
    static Net::Traffic* componentTraffic(auto& runtime) noexcept {
        auto* profiler = runtime.profiler_;
        return profiler ? &profiler->pendingTraffic_ : nullptr;
    }
    const History& latencyHistory() const { return latency_; }
    // Publish the most recent session tick on the same thread as frame().
    static void network(auto& runtime, const Net::Metrics& sample) noexcept {
        if (auto* profiler = runtime.profiler_) profiler->pendingNetwork_ = sample;
    }
    const History& history() const { return history_; }
    const History& gpuHistory() const { return gpuHistory_; }
    // Each complete GPU sample includes a zero for passes skipped that frame.
    const History& gpuHistory(GpuPass pass) const { return gpuPasses_[static_cast<unsigned>(pass)]; }
    const History& allocationHistory() const { return allocationHistory_; }
    bool gpuUnavailable() const { return unavailable_; }
    const History& systemHistory(unsigned index) const { return systemHistory_[index]; }
    static void allocation(std::size_t bytes) noexcept {
        if (!tracking_) return;
        auto& frame = tracking_->pending();
        auto& totals = frame.allocations;
        ++totals.calls;
        totals.bytes += bytes;
        frame.largest = std::max(frame.largest, bytes);
        unsigned bucket{};
        while (bucket < std::size(Snapshot::limits) && bytes > Snapshot::limits[bucket]) ++bucket;
        ++frame.sizes[bucket].calls;
        frame.sizes[bucket].bytes += bytes;
    }
    const Snapshot& latest() const { return frames_[current_]; }
    [[nodiscard]] auto frame(auto& runtime, std::uint64_t peakResidentBytes = 0) {
        return Capture(runtime, *this, peakResidentBytes);
    }
    [[nodiscard]] static auto zone(auto& runtime, std::string_view phase, std::string_view name) {
        if constexpr (requires { runtime.profiler_; }) return Zone(runtime.profiler_, phase, name);
        else return Zone(nullptr, phase, name);
    }
};
}
#endif
