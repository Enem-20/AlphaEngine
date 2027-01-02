#pragma once

#if !ALPHA_PS1
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>

namespace Alpha::Engine {

// Forward lighting is timed together with the geometry shaded by those draws.
enum class GpuPass : std::uint8_t { Setup, Shadow, Geometry, Lighting, PostProcess, UI, Count };
struct GpuTimings {
    std::uint32_t total{};
    std::array<std::uint32_t, static_cast<unsigned>(GpuPass::Count)> ns{};
    bool breakdown{};
};

struct GpuMemory {
    // Device-local heaps as reported by VK_EXT_memory_budget. Includes shared heaps on UMA.
    std::uint64_t usage{}, budget{}, capacity{};
    // Logical resource sizes, independent of driver accounting and swapchain implementation.
    std::uint64_t textures{}, cachedTextures{}, meshes{}, targets{};
    // These are overlapping views of tracked resources, not additional usage.
    std::uint64_t poolReserved{}, poolFree{}, poolFragmented{};
    std::uint32_t poolBlocks{};
    std::uint64_t streamingBudget{}, streamedTextures{}, streamedUploads{};
    std::uint32_t reducedTextures{};
    std::uint64_t tracked() const noexcept { return textures + cachedTextures + meshes + targets; }
};

// Vulkan may finish on another thread. Never block a frame waiting for a diagnostic.
template<class Sample>
class GpuSampleChannel {
    std::atomic_flag busy_{};
    std::atomic<std::uint32_t> ready_{};
    Sample sample_{};
public:
    void publish(std::uint32_t session, Sample sample) noexcept {
        if (busy_.test_and_set(std::memory_order_acquire)) return;
        sample_ = sample;
        ready_.store(session, std::memory_order_relaxed);
        busy_.clear(std::memory_order_release);
    }
    std::optional<Sample> take(std::uint32_t session) noexcept {
        if (!session || !ready_.load(std::memory_order_relaxed) ||
            busy_.test_and_set(std::memory_order_acquire)) return {};
        const bool current = ready_.exchange(0, std::memory_order_relaxed) == session;
        const auto sample = sample_;
        busy_.clear(std::memory_order_release);
        if (!current) return {};
        return sample;
    }
};

using GpuMemoryChannel = GpuSampleChannel<GpuMemory>;

class GpuProfile {
    GpuSampleChannel<GpuTimings> timings_;
    std::uint32_t sequence_{}, active_{};
    GpuMemoryChannel memory_;
    bool sampleMemory_{};

public:
    static constexpr std::uint32_t unavailable = UINT32_MAX;
    struct Request {
        GpuProfile* target{};
        std::uint32_t session{};
        bool sampleMemory{};

        void publishMemory(GpuMemory memory) const noexcept {
            if (target && sampleMemory) target->memory_.publish(session, memory);
        }

        explicit operator bool() const noexcept { return target != nullptr; }
        void publish(GpuTimings sample) const noexcept {
            if (target) target->timings_.publish(session, sample);
        }
        void publish(std::uint64_t ns) const noexcept {
            publish(GpuTimings{ns < unavailable ? std::uint32_t(ns) : unavailable});
        }
    };

    std::uint32_t begin(std::uint32_t session, bool sampleMemory = false) noexcept {
        sampleMemory_ = sampleMemory;
        if (!session || session != sequence_) {
            if (!++sequence_) ++sequence_;
        }
        return active_ = sequence_;
    }
    std::optional<GpuMemory> takeMemory() noexcept { return memory_.take(active_); }
    std::optional<GpuTimings> finishTimings() noexcept {
        auto result = timings_.take(active_);
        active_ = 0;
        return result;
    }
    std::optional<std::uint32_t> finish() noexcept {
        if (auto result = finishTimings()) return result->total;
        return {};
    }
    static Request request(GpuProfile* profile) noexcept {
        return profile && profile->active_ ? Request{profile, profile->active_, profile->sampleMemory_} : Request{};
    }
};

}
#endif
