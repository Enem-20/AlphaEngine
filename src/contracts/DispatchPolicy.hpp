#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace Alpha::Engine::detail {

class DispatchPolicy {
    static constexpr std::size_t window = 5;
    static constexpr unsigned reviewPeriod = 24;
    std::array<std::uint64_t, window> samples_{};
    std::size_t filled_{};
    std::size_t limit_{};
    std::size_t next_{}, best_{};
    double bestTime_{};
    unsigned settled_{}, reviewAfter_{};
    bool larger_{};
    bool exploring_{};

    void start() noexcept {
        filled_ = settled_ = best_ = 0;
        reviewAfter_ = reviewPeriod;
        next_ = limit_;
        exploring_ = true;
        larger_ = false;
    }
public:
    explicit DispatchPolicy(std::size_t limit = 1) noexcept : limit_(limit) { start(); }
    std::size_t participants() const noexcept { return next_; }

    void observe(std::uint64_t nanoseconds) noexcept {
        if (next_ < limit_ && best_ && nanoseconds > 100'000 && nanoseconds > 8 * bestTime_) {
            start();
            return;
        }
        samples_[filled_++] = std::max<std::uint64_t>(1, nanoseconds);
        if (filled_ < window) return;
        filled_ = 0;
        std::ranges::sort(samples_);
        const auto time = static_cast<double>(samples_[window / 2]);
        if (next_ == best_) {
            if (time > 2 * bestTime_ || time * 2 < bestTime_) {
                start();
                return;
            }
            bestTime_ += (time - bestTime_) * 0.25;
            if (++settled_ == reviewAfter_) {
                settled_ = 0;
                if (best_ == 1 || (larger_ && best_ < limit_))
                    next_ = best_ > limit_ / 2 ? limit_ : best_ * 2;
                else next_ = best_ / 2;
                larger_ = !larger_;
            }
            return;
        }
        const auto threshold = next_ < best_ ? 1.04 : 0.92;
        reviewAfter_ = best_ == limit_ && time > 1.2 * bestTime_ ? 4 * reviewPeriod : reviewPeriod;
        if (!best_ || time <= bestTime_ * threshold) {
            best_ = next_;
            bestTime_ = time;
            if (exploring_ && next_ > 1) {
                next_ /= 2;
                return;
            }
        }
        exploring_ = false;
        next_ = best_;
    }
};

}
