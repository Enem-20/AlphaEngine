#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Parallel.hpp>

#include <Alpha/ThreadManagement/IndexTask.hpp>
#include <Alpha/ThreadManagement/Task.hpp>
#include <tuple>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <type_traits>
#include <utility>

namespace Alpha::Engine::detail {
struct World;
class DispatchPolicy;
template<class T> inline constexpr std::byte taskTag{};
template<class T> inline constexpr bool isJobResult = false;
template<class T> inline constexpr bool isJobResult<Result<T>> = true;

template<class F> std::uintptr_t taskKey(F& fn) noexcept {
    using T = std::decay_t<F>;
    if constexpr (std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>)
        return reinterpret_cast<std::uintptr_t>(fn);
    else return reinterpret_cast<std::uintptr_t>(&taskTag<T>);
}
}

namespace Alpha::Engine {

struct JobTrace;

class ALPHA_API Jobs {
public:
    [[nodiscard]] static Result<Jobs> create(std::size_t workers = 0);
    ~Jobs();
    Jobs(Jobs&&) noexcept;
    Jobs& operator=(Jobs&&) = delete;
    Jobs(const Jobs&) = delete;
    Jobs& operator=(const Jobs&) = delete;

    [[nodiscard]] std::size_t workerCount() const noexcept;

    void setAdaptive(bool enabled) noexcept;
    [[nodiscard]] bool adaptive() const noexcept;
    struct Dispatch {
        std::size_t participants{}, grain{};
    };
    [[nodiscard]] Dispatch lastDispatch() const noexcept;
    static JobTrace* trace(JobTrace* sink) noexcept;

    [[nodiscard]] std::size_t workerIndex() const noexcept;

    [[nodiscard]] Status waitIdle();

    template<class F>
    [[nodiscard]] auto submit(F&& fn) -> std::future<std::invoke_result_t<std::decay_t<F>&>> {
        using Callable = std::decay_t<F>;
        using Output = std::invoke_result_t<Callable&>;
        std::packaged_task<Output(Callable&)> task(
            [](Callable& call) -> Output { return std::invoke(call); });
        auto result = task.get_future();
        if (!enqueue([task = std::move(task), call = std::forward<F>(fn)]() mutable { task(call); })) {
            // Preserve the error channel for async engine APIs, including saveGameAsync.
            if constexpr (detail::isJobResult<Output>) {
                std::promise<Output> rejected;
                rejected.set_value(Output(fail("Job queue is closed")));
                return rejected.get_future();
            }
            return {};
        }
        return result;
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn) {
        return indices(count, fn, 0, detail::taskKey(fn));
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn, std::size_t grain) {
        if (!grain) return fail("parallelFor requires a positive grain");
        return indices(count, fn, grain, detail::taskKey(fn));
    }

    template<class F>
    [[nodiscard]] Status parallelForRanges(std::size_t count, F&& fn, std::size_t grain) {
        if (!grain) return fail("parallelForRanges requires a positive grain");
        auto plan = choose(count, grain, detail::taskKey(fn));
        if (!count) return {};
        return execute(plan, [&](std::size_t block) {
            const auto first = block * grain;
            return runTask(fn, first, first + std::min(grain, count - first));
        });
    }

    template<class... F>
    [[nodiscard]] Status invokeAll(F&&... tasks) {
        auto callbacks = std::tuple{[&tasks](std::size_t) { return runTask(tasks); }...};
        return std::apply([&](auto&... callback) {
            std::array<Threading::IndexTask, sizeof...(F)> group{callback...};
            return parallelFor(group.size(), [&group](std::size_t i) { return group[i](i); }, 1);
        }, callbacks);
    }

private:
    friend struct detail::World;
    friend class GameDevice;
    struct State;
    explicit Jobs(std::unique_ptr<State> state) noexcept;
    struct Plan {
        Dispatch dispatch;
        std::size_t blocks;
        detail::DispatchPolicy* profile;
    };
    Plan choose(std::size_t count, std::size_t grain, std::uintptr_t key) const noexcept;
    Status execute(Plan plan, Threading::IndexTask fn);

    template<class F>
    Status indices(std::size_t count, F& fn, std::size_t grain, std::uintptr_t key) {
        auto plan = choose(count, grain, key);
        if (!count) return {};
        detail::IndexBatch batch{fn, count, plan.dispatch.grain};
        auto status = execute(plan, [&](std::size_t block) -> Status {
            batch(block);
            return {};
        });
        if (!status) return status;
        return std::move(batch.result);
    }

    template<class F, class... Args>
    static Status runTask(F& fn, Args... args) {
        if constexpr (std::is_void_v<std::invoke_result_t<F&, Args...>>) {
            std::invoke(fn, args...);
            return {};
        } else {
            return std::invoke(fn, args...);
        }
    }

    std::unique_ptr<State> state_;

    [[nodiscard]] bool enqueue(Threading::Task fn);
    [[nodiscard]] Status close();
};

}
