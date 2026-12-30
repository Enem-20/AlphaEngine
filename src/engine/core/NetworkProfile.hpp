#pragma once
#if !ALPHA_PS1

#include <Alpha/Engine/NetworkMetrics.hpp>
#include <Alpha/Engine/NetworkTraffic.hpp>
#include <chrono>

namespace Alpha::Engine::Net {

// Network ticks and render frames do not have the same cadence. Compute rates
// from cumulative counters and elapsed wall time, including frames with no tick.
class Profile {
    using Time = std::chrono::steady_clock::time_point;
    Metrics latest_{};
    Time last_{}, start_{};
    std::uint64_t sent_{}, received_{};
    bool active_{};

    void baseline(Time now) {
        start_ = now;
        sent_ = latest_.sentBytes;
        received_ = latest_.receivedBytes;
    }

public:
    struct Rate { float sentKiB{}, receivedKiB{}; };
    Rate perSecond{};
    Traffic traffic;

    const Metrics& latest() const { return latest_; }
    bool active() const { return active_; }

    // True when a new sampling interval begins, including a restarted session.
    bool sample(const Metrics& value, Time now) {
        const bool restart = !active_ || now - last_ >= std::chrono::seconds(1) ||
            value.reconnects != latest_.reconnects ||
            value.sentBytes < latest_.sentBytes || value.receivedBytes < latest_.receivedBytes;
        latest_ = value;
        last_ = now;
        active_ = true;
        if (restart) {
            baseline(now);
            perSecond = {};
            traffic.clear();
        } else if (now - start_ >= std::chrono::milliseconds(250)) {
            const double divisor = 1024. * std::chrono::duration<double>(now - start_).count();
            perSecond = {float((value.sentBytes - sent_) / divisor), float((value.receivedBytes - received_) / divisor)};
            baseline(now);
        }
        return restart;
    }

    void expire(Time now) {
        if (active_ && now - last_ >= std::chrono::seconds(1)) *this = {};
    }
};

} // namespace Alpha::Engine::Net
#endif
