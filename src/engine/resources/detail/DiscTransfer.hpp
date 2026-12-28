#pragma once

#include <Alpha/Contracts/Result.hpp>

namespace Alpha::Engine::detail {
// The CD controller has a single command queue. A foreground archive read may
// finish the active transfer, but must never overwrite its completion status.
class DiscTransfer {
    int state_{};
    static inline bool streaming_{};
    static inline DiscTransfer* active_{};
    static bool begin(unsigned sector, unsigned count, unsigned char* target);
public:
    DiscTransfer() = default;
    DiscTransfer(const DiscTransfer&) = delete;
    DiscTransfer& operator=(const DiscTransfer&) = delete;
    ~DiscTransfer() { wait(); }
    static bool available() { return !active_; }
    void wait() { if (active_ == this) drain(); }
    static void drain();
    // Only a stream enables arbitration. The archive path never writes this
    // flag, so it is constant false in LTO builds without streamed data.
    [[nodiscard]] Status start(unsigned sector, unsigned count, unsigned char* target) {
        if (active_) return fail("CD transfer in progress");
        if (!begin(sector, count, target)) return fail("Cannot start region transfer");
        streaming_ = true;
        active_ = this;
        state_ = 1;
        return {};
    }
    [[nodiscard]] Result<bool> poll();
};
}
