#pragma once
#include <Alpha/Engine/Datagram.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>
#if !ALPHA_PS1
#include <chrono>
#include <vector>
#endif

namespace Alpha::Engine::Net::transport {

// Each session owns its delayed datagrams. Jitter may reorder sends. No
// worker thread, sleeping, socket ownership or allocation on the fast path.
class Link {
#if !ALPHA_PS1
    struct Pending {
        Endpoint to;
        unsigned due;
        std::vector<unsigned char> bytes;
    };
    std::vector<Pending> queue_;
    unsigned random_{0x674ab13u}, now_{};
    Simulation options_{};

    unsigned roll(unsigned count) {
        random_ = random_ * 1664525u + 1013904223u;
        return unsigned((std::uint64_t(random_) * count) >> 32);
    }
#endif
public:
    static unsigned milliseconds() {
#if !ALPHA_PS1
        using namespace std::chrono;
        return unsigned(duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count());
#else
        return 0;
#endif
    }
    void reset() {
#if !ALPHA_PS1
        queue_.clear();
#endif
    }
    [[nodiscard]] Status advance(auto& socket, const auto& runtime, unsigned now) {
#if !ALPHA_PS1
        if constexpr (requires { runtime.networkSimulation; }) options_ = runtime.networkSimulation;
        now_ = now;
        unsigned kept{};
        Status status{};
        for (auto& packet : queue_) {
            if (now - packet.due < 0x80000000u) {
                if (auto s = socket.send(packet.to, packet.bytes); !s) status = std::move(s);
            } else {
                if (&packet != &queue_[kept]) queue_[kept] = std::move(packet);
                ++kept;
            }
        }
        queue_.resize(kept);
        return status;
#else
        return {};
#endif
    }

    [[nodiscard]] Status send(auto& socket, Endpoint to, std::span<const unsigned char> bytes, Metrics& metrics) {
#if !ALPHA_PS1
        if (options_.lossPercent && roll(100) < options_.lossPercent) {
            ++metrics.simulatedDrops;
            return {};
        }
        const unsigned lag = options_.lagMs > 1000 ? 1000 : options_.lagMs;
        const unsigned jitter = options_.jitterMs > 1000 ? 1000 : options_.jitterMs;
        const unsigned delay = lag + (jitter ? roll(2 * jitter + 1) : 0);
        if (delay > jitter) {
            if (queue_.size() >= 4096) ++metrics.simulatedDrops;
            else {
                queue_.push_back({to, now_ + delay - jitter, {bytes.begin(), bytes.end()}});
                ++metrics.delayed;
            }
            return {};
        }
#endif
        return socket.send(to, bytes);
    }
};
} // namespace Alpha::Engine::Net::transport
