#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <functional>
#include <type_traits>

namespace Alpha::Engine::detail {

constexpr std::size_t defaultGrain(std::size_t count, std::size_t workers) noexcept {
    const auto target = count / std::max<std::size_t>(workers, 1) / 8;
    return std::bit_floor(std::max<std::size_t>(target, 1));
}

constexpr std::size_t blockCount(std::size_t count, std::size_t grain) noexcept {
    return count ? 1 + (count - 1) / grain : 0;
}

template<class F>
struct IndexBatch {
    F& fn;
    std::size_t count, grain;
    Status result{};
    std::atomic_flag failed{};

    void operator()(std::size_t block) {
        const auto first = block * grain;
        const auto last = first + std::min(count - first, grain);
        for (auto i = first; i < last; ++i) {
            if constexpr (std::is_void_v<std::invoke_result_t<F&, std::size_t>>) {
                std::invoke(fn, std::size_t(i));
            } else {
                Status status = std::invoke(fn, std::size_t(i));
                if (!status && !failed.test_and_set(std::memory_order_relaxed)) result = std::move(status);
            }
        }
    }
};

}
