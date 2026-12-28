#pragma once

#if !ALPHA_PS1
#include <atomic>
#include <cstdint>
#include <optional>

namespace Alpha::Engine {

struct GpuMemory {
    // Device-local heaps as reported by VK_EXT_memory_budget. Includes shared heaps on UMA.
    std::uint64_t usage{}, budget{}, capacity{};
    // Logical resource sizes, independent of driver accounting and swapchain implementation.
    std::uint64_t textures{}, cachedTextures{}, meshes{}, targets{};
    std::uint64_t tracked() const noexcept { return textures + cachedTextures + meshes + targets; }
};

// Vulkan may finish on another thread. Never block a frame waiting for a diagnostic.
class GpuMemoryChannel {
    std::atomic_flag busy_{};
    std::atomic<std::uint32_t> ready_{};
    GpuMemory sample_{};
public:
    void publish(std::uint32_t session, GpuMemory sample) noexcept {
        if (busy_.test_and_set(std::memory_order_acquire)) return;
        sample_ = sample;
        ready_.store(session, std::memory_order_relaxed);
        busy_.clear(std::memory_order_release);
    }
    std::optional<GpuMemory> take(std::uint32_t session) noexcept {
        if (!session || !ready_.load(std::memory_order_relaxed) ||
            busy_.test_and_set(std::memory_order_acquire)) return {};
        const bool current = ready_.exchange(0, std::memory_order_relaxed) == session;
        const auto sample = sample_;
        busy_.clear(std::memory_order_release);
        if (!current) return {};
        return sample;
    }
};

class GpuProfile {
    std::atomic<std::uint64_t> result_{};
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
        void publish(std::uint64_t ns) const noexcept {
            if (target) target->result_.store((std::uint64_t(session) << 32) | (ns < unavailable ? ns : unavailable),
                                               std::memory_order_relaxed);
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
    std::optional<std::uint32_t> finish() noexcept {
        const auto result = result_.exchange(0, std::memory_order_relaxed);
        const bool current = active_ && result >> 32 == active_;
        active_ = 0;
        if (!current) return {};
        return static_cast<std::uint32_t>(result);
    }
    static Request request(GpuProfile* profile) noexcept {
        return profile && profile->active_ ? Request{profile, profile->active_, profile->sampleMemory_} : Request{};
    }
};

}
#endif
