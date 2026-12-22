#pragma once

#if ALPHA_PS1 && __has_include(<hwregs_c.h>) && __has_include(<psxgpu.h>)
#include <hwregs_c.h>
#include <psxgpu.h>
#elif !ALPHA_PS1
#include <algorithm>
#include <chrono>
#endif

namespace Alpha::Engine {
class FrameClock {
#if ALPHA_PS1
    unsigned previousBlank_{};
    unsigned short previousLine_{};
    bool running_{};
#else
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
#elif __has_include(<hwregs_c.h>) && __has_include(<psxgpu.h>)
        if (fixed) {
            running_ = false;
            return 1.f / 60;
        }
        const auto blank = static_cast<unsigned>(VSync(-1));
        const auto line = static_cast<unsigned short>(TIMER_VALUE(1));
        const auto elapsed = static_cast<unsigned short>(line - previousLine_);
        const auto blanks = blank - previousBlank_;
        previousBlank_ = blank;
        previousLine_ = line;
        const bool pal = GetVideoMode() == MODE_PAL;
        if (!running_) {
            running_ = true;
            return pal ? 1.f / 50 : 1.f / 60;
        }
        if (blanks > 7) return .1f;
        const float seconds = elapsed * (pal ? 1.f / 15625 : 1.f / 15734);
        return seconds < .1f ? seconds : .1f;
#else
        return 1.f / 60;
#endif
    }
};
}
