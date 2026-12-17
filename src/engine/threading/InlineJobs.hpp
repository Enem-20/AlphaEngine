#pragma once

#include <Alpha/Engine/detail/ScriptReflection.hpp>
#include <cstddef>

namespace Alpha::Engine {

class InlineJobs {
public:
    struct Dispatch { std::size_t participants{}, grain{}; };
    constexpr std::size_t workerCount() const noexcept { return 1; }
    constexpr std::size_t workerIndex() const noexcept { return 0; }
    constexpr bool adaptive() const noexcept { return false; }
    [[nodiscard]] Status setAdaptive(bool enabled) {
        if (enabled) return fail("Adaptive scheduling requires a worker pool");
        return {};
    }
    [[nodiscard]] Status waitIdle() const noexcept { return {}; }
    Dispatch lastDispatch() const noexcept { return last_; }

    template<class F>
    [[nodiscard]] Status parallelForRanges(std::size_t count, F&& fn, std::size_t grain) {
        if (!grain) return fail("parallelForRanges requires a positive grain");
        Status result;
        for (std::size_t i = 0, end; i < count; i = end) {
            end = grain < count - i ? i + grain : count;
            if (auto status = detail::invokeChecked(fn, i, end); !status && result) result = static_cast<Status&&>(status);
        }
        last_ = {count ? 1u : 0u, grain};
        return result;
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn, std::size_t grain) {
        return parallelForRanges(count, [&](auto first, auto end) -> Status {
            Status result;
            for (; first < end; ++first)
                if (auto status = detail::invokeChecked(fn, first); !status && result) result = static_cast<Status&&>(status);
            return result;
        }, grain);
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn) {
        return parallelFor(count, fn, count ? count : 1);
    }

    template<class... F> [[nodiscard]] Status invokeAll(F&&... tasks) {
        Status status;
        auto invoke = [&](auto& task) {
            if (auto result = detail::invokeChecked(task); !result && status) status = static_cast<Status&&>(result);
        };
        (invoke(tasks), ...);
        return status;
    }
private:
    Dispatch last_{};
};

}
