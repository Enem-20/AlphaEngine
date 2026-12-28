#pragma once
#include "RevisionJob.hpp"
#include <chrono>

namespace Editor::Vcs {
// This second worker can only ask for read-only Perforce status. It never
// owns a pending write, and does not prevent browsing the local snapshot.
class ConnectionWatch {
    using Clock = std::chrono::steady_clock;
    using Seconds = std::chrono::seconds;
    RevisionJob probe_;
    Clock::time_point next_{};
    Seconds delay_{2};
    bool enabled_{}, discard_{};

  public:
    void cancel() {
        enabled_ = false;
        discard_ = probe_.running();
        if (discard_) probe_.cancel();
    }
    void start(bool immediate = true) {
        if (enabled_) return;
        enabled_ = true;
        delay_ = Seconds(2);
        next_ = Clock::now() + (immediate ? Seconds(0) : delay_);
    }
    bool checking() const { return enabled_ && probe_.running() && !discard_; }
    std::optional<Response> poll(const std::filesystem::path& root, bool idle) {
        if (discard_) {
            if (!probe_.take()) return {};
            discard_ = false;
        }
        if (!enabled_ || !idle) return {};
        if (!probe_.running()) {
            if (Clock::now() >= next_)
                probe_.submit(root, {.kind = Request::Kind::Probe, .provider = Provider::Perforce});
            return {};
        }
        auto response = probe_.take();
        if (!response) return {};
        if (response->state) {
            enabled_ = false;
        } else {
            next_ = Clock::now() + delay_;
            delay_ = std::min(Seconds(60), delay_ * 2);
        }
        return response;
    }
};
} // namespace Editor::Vcs
