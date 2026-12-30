#pragma once

#if ALPHA_PS1 && __has_include(<hwregs_c.h>) && __has_include(<psxgpu.h>)
#include <hwregs_c.h>
#include <psxgpu.h>
#elif !ALPHA_PS1
#include <algorithm>
#include <chrono>
#endif

namespace Alpha::Engine {
namespace detail {
// Counter 1 is already free-running at the video line rate. Never reset it
// for an individual job: the frame clock and profiling use it too.
struct ScanlineClock {
    static unsigned short now() {
#if ALPHA_PS1 && __has_include(<hwregs_c.h>) && __has_include(<psxgpu.h>)
        return static_cast<unsigned short>(TIMER_VALUE(1));
#else
        return 0;
#endif
    }
    static constexpr unsigned short elapsed(unsigned short start, unsigned short end) {
        return static_cast<unsigned short>(end - start);
    }
    // One PAL line takes 64 us, NTSC about 63.56 us. Round up for short
    // budgets. A per-frame limit is far shorter than the four-second wrap.
    static constexpr unsigned short lines(unsigned us) {
        return us > 65535u * 64 ? 65535 : static_cast<unsigned short>((us + 63) / 64);
    }
};

// An operation is atomic. Allow at least one per step to avoid starvation.
// A zero budget makes the update deterministic and avoids timer reads.
class StepDeadline {
#if ALPHA_PS1
    unsigned short limit_, start_;
public:
    explicit StepDeadline(unsigned us) : limit_(ScanlineClock::lines(us)), start_(limit_ ? ScanlineClock::now() : 0) {}
    bool expired(unsigned completed) const {
        return completed && limit_ && ScanlineClock::elapsed(start_, ScanlineClock::now()) >= limit_;
    }
#else
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline_{};
public:
    explicit StepDeadline(unsigned microseconds) {
        if (microseconds) deadline_ = Clock::now() + std::chrono::microseconds(microseconds);
    }
    bool expired(unsigned completed) const {
        return completed && deadline_ != Clock::time_point{} && Clock::now() >= deadline_;
    }
#endif
};

} // namespace detail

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
        const auto line = detail::ScanlineClock::now();
        const auto elapsed = detail::ScanlineClock::elapsed(previousLine_, line);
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
