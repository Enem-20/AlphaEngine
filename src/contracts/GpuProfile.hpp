#pragma once

#if !ALPHA_PS1
#include <atomic>
#include <cstdint>
#include <optional>

namespace Alpha::Engine {

class GpuProfile {
    std::atomic<std::uint64_t> result_{};
    std::uint32_t sequence_{}, active_{};

public:
    static constexpr std::uint32_t unavailable = UINT32_MAX;
    struct Request {
        GpuProfile* target{};
        std::uint32_t session{};

        explicit operator bool() const noexcept { return target != nullptr; }
        void publish(std::uint64_t ns) const noexcept {
            if (target) target->result_.store((std::uint64_t(session) << 32) | (ns < unavailable ? ns : unavailable),
                                               std::memory_order_relaxed);
        }
    };

    std::uint32_t begin(std::uint32_t session) noexcept {
        if (!session || session != sequence_) {
            if (!++sequence_) ++sequence_;
        }
        return active_ = sequence_;
    }
    std::optional<std::uint32_t> finish() noexcept {
        const auto result = result_.exchange(0, std::memory_order_relaxed);
        const bool current = active_ && result >> 32 == active_;
        active_ = 0;
        if (!current) return {};
        return static_cast<std::uint32_t>(result);
    }
    static Request request(GpuProfile* profile) noexcept {
        return profile && profile->active_ ? Request{profile, profile->active_} : Request{};
    }
};

}
#endif
