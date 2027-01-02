#pragma once

#include <Alpha/Engine/InlineJobs.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/Jobs.hpp>
#endif
#include <type_traits>

namespace Alpha::Engine {

#if ALPHA_PS1
template<class T>
class GameTask {
    friend class GameJobs;
    struct Done {};
    using Value = std::conditional_t<std::is_void_v<T>, Done, T>;
    Value value_;
    bool ready_{true};

    explicit GameTask(Value&& value) : value_(static_cast<Value&&>(value)) {}
public:
    GameTask(GameTask&& other) : value_(static_cast<Value&&>(other.value_)), ready_(other.ready_) {
        other.ready_ = false;
    }
    [[nodiscard]] bool valid() const noexcept { return ready_; }
    void wait() const noexcept {}
    T get() {
        ready_ = false;
        if constexpr (!std::is_void_v<T>) return static_cast<T&&>(value_);
    }
};
#else
template<class T>
using GameTask = std::future<T>;
#endif

class GameJobs {
    friend class GameDevice;
    InlineJobs inline_;
#if ALPHA_PS1
    template<class Self, class F>
    static auto dispatch(Self& self, F&& call) { return call(self.inline_); }
#else
    Jobs* pool_{};
    void bind(Jobs& pool) noexcept { pool_ = &pool; }
    template<class Self, class F>
    static auto dispatch(Self& self, F&& call) {
        if (self.pool_) return call(*self.pool_);
        return call(self.inline_);
    }
#endif

public:
    using Dispatch = InlineJobs::Dispatch;
#if !ALPHA_PS1
    static JobTrace* trace(JobTrace* sink) noexcept { return Jobs::trace(sink); }
#endif

    GameJobs() noexcept = default;
    GameJobs(const GameJobs&) = delete;
    GameJobs& operator=(const GameJobs&) = delete;

    [[nodiscard]] std::size_t workerCount() const noexcept {
        return dispatch(*this, [](const auto& jobs) { return jobs.workerCount(); });
    }
    [[nodiscard]] std::size_t workerIndex() const noexcept {
        return dispatch(*this, [](const auto& jobs) { return jobs.workerIndex(); });
    }
    [[nodiscard]] Dispatch lastDispatch() const noexcept {
        return dispatch(*this, [](const auto& jobs) {
            const auto d = jobs.lastDispatch();
            return Dispatch{d.participants, d.grain};
        });
    }

    [[nodiscard]] bool adaptive() const noexcept {
        return dispatch(*this, [](const auto& jobs) { return jobs.adaptive(); });
    }
    [[nodiscard]] Status setAdaptive(bool enabled) {
        return dispatch(*this, [enabled](auto& jobs) -> Status {
            if constexpr (std::is_void_v<decltype(jobs.setAdaptive(enabled))>) {
                jobs.setAdaptive(enabled);
                return {};
            } else return jobs.setAdaptive(enabled);
        });
    }
    [[nodiscard]] Status waitIdle() {
        return dispatch(*this, [](auto& jobs) { return jobs.waitIdle(); });
    }

    template<class F>
    [[nodiscard]] auto submit(F&& fn) -> GameTask<std::invoke_result_t<std::decay_t<F>&>> {
        using Output = std::invoke_result_t<std::decay_t<F>&>;
#if ALPHA_PS1
        std::decay_t<F> call(static_cast<F&&>(fn));
        if constexpr (std::is_void_v<Output>) {
            call();
            return GameTask<void>({});
        } else return GameTask<Output>(call());
#else
        if (pool_) return pool_->submit(static_cast<F&&>(fn));
        std::packaged_task<Output()> call(static_cast<F&&>(fn));
        auto result = call.get_future();
        call();
        return result;
#endif
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn) {
        return dispatch(*this, [&](auto& jobs) { return jobs.parallelFor(count, fn); });
    }
    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn, std::size_t grain) {
        return dispatch(*this, [&](auto& jobs) { return jobs.parallelFor(count, fn, grain); });
    }
    template<class F>
    [[nodiscard]] Status parallelForRanges(std::size_t count, F&& fn, std::size_t grain) {
        return dispatch(*this, [&](auto& jobs) { return jobs.parallelForRanges(count, fn, grain); });
    }
    template<class... F>
    [[nodiscard]] Status invokeAll(F&&... tasks) {
        if constexpr (!sizeof...(F)) return {};
        else return dispatch(*this, [&](auto& jobs) { return jobs.invokeAll(tasks...); });
    }
};

}
