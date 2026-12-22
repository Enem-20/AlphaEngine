#pragma once

#if !ALPHA_PS1
#include <algorithm>
#include <chrono>
#endif

namespace Alpha::Engine {
class FrameClock {
#if !ALPHA_PS1
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous_{};
    bool running_{};
#endif

  public:
    float tick(bool fixed = false) {
#if !ALPHA_PS1
        auto now = Clock::now();
        auto seconds = running_ && !fixed ? std::chrono::duration<float>(now - previous_).count() : 1.f / 60;
        running_ = !fixed;
        previous_ = now;
        return std::clamp(seconds, 0.f, .1f);
#else
        return 1.f / 60;
#endif
    }
};
}
