#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace Alpha::Engine::Render::vulkan {

template<class T>
class ReusePool {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        std::shared_ptr<T> resource;
        std::uint64_t bytes;
        unsigned frame;
        Clock::time_point retained;
    };
    std::vector<Entry> entries_;
    std::uint64_t total_{};
    unsigned frame_{};
    Clock::time_point now_{};
    const std::uint64_t budget_;
    const unsigned limit_;
    static constexpr unsigned lifetime = 120;
    static constexpr auto minimumAge = std::chrono::milliseconds(150);

    std::shared_ptr<T> remove(std::size_t index) {
        total_ -= entries_[index].bytes;
        auto result = std::move(entries_[index].resource);
        entries_.erase(entries_.begin() + index);
        return result;
    }

public:
    ReusePool(std::uint64_t budget, unsigned limit) : budget_(budget), limit_(limit) {}

    std::uint64_t bytes() const noexcept { return total_; }

    void trim(std::uint64_t bytes) {
        while (total_ > bytes) remove(0);
    }

    void advance(Clock::time_point now) {
        ++frame_;
        now_ = now;
        while (!entries_.empty() && frame_ - entries_.front().frame >= lifetime &&
               now_ - entries_.front().retained >= minimumAge)
            remove(0);
    }

    void retain(std::shared_ptr<T> resource, std::uint64_t bytes) {
        if (!resource || !limit_ || bytes > budget_) return;
        while (entries_.size() >= limit_ || total_ > budget_ - bytes)
            remove(0);
        entries_.push_back({std::move(resource), bytes, frame_, now_});
        total_ += bytes;
    }

    std::shared_ptr<T> take(auto matches) {
        auto best = entries_.size();
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto& entry = entries_[i];
            if (entry.resource.use_count() == 1 && matches(*entry.resource) &&
                (best == entries_.size() || entry.bytes < entries_[best].bytes))
                best = i;
        }
        return best == entries_.size() ? nullptr : remove(best);
    }

    void clear() {
        entries_.clear();
        total_ = 0;
    }
};

}
