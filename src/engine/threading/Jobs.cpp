#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/ThreadManagement/ThreadScheduler.hpp>
#include <Alpha/Contracts/DispatchPolicy.hpp>

#include <chrono>
#include <new>

namespace Alpha::Engine {
namespace {

std::uint64_t generation(bool enabled) noexcept {
    static std::atomic<std::uint64_t> next{2};
    return next.fetch_add(2, std::memory_order_relaxed) | std::uint64_t(enabled);
}

struct Profile {
    std::uint64_t generation{};
    std::uintptr_t key{};
    std::size_t grain{}, sizeClass{};
    detail::DispatchPolicy policy;
};

struct History {
    std::array<Profile, 32> slots;
    std::size_t cursor{};
    std::uint64_t lastPool{};
    Jobs::Dispatch last{};

    detail::DispatchPolicy* get(std::uint64_t pool, std::uintptr_t key, std::size_t count,
                                std::size_t grain, std::size_t workers) noexcept {
        const std::size_t sizeClass = std::bit_width(count - 1);
        for (auto& entry : slots) {
            if (entry.generation == pool && entry.key == key && entry.grain == grain &&
                entry.sizeClass == sizeClass) return &entry.policy;
        }
        auto& entry = slots[cursor++ % slots.size()];
        entry = {pool, key, grain, sizeClass, detail::DispatchPolicy(workers)};
        return &entry.policy;
    }
};

thread_local History history;
}

struct Jobs::State {
    ThreadScheduler scheduler;
    std::atomic<std::uint64_t> mode{generation(true)};
    std::atomic_bool accepting{true};
    std::atomic<unsigned> submissions{};

    // Keep the interval between checking admission and publishing work visible to close().
    struct Submission {
        State& state;
        explicit Submission(State& s) : state(s) { ++state.submissions; }
        ~Submission() {
            if (--state.submissions == 0 && !state.accepting) state.submissions.notify_all();
        }
        bool allowed() const noexcept {
            // Workers finish nested operations of already admitted tasks inline.
            return state.accepting || state.scheduler.workerIndex() < state.scheduler.workerCount();
        }
    };
};

Jobs::Jobs(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}
Jobs::Jobs(Jobs&&) noexcept = default;

Result<Jobs> Jobs::create(std::size_t workers) {
    std::unique_ptr<State> state(new (std::nothrow) State);
    if (!state) return fail("Cannot allocate thread scheduler");
    if (auto status = state->scheduler.initialize(workers); !status)
        return std::unexpected(std::move(status).error());
    return Jobs(std::move(state));
}

Jobs::~Jobs() {
    if (state_) state_->scheduler.shutdown();
}

std::size_t Jobs::workerCount() const noexcept { return state_->scheduler.workerCount(); }
std::size_t Jobs::workerIndex() const noexcept { return state_->scheduler.workerIndex(); }
Status Jobs::waitIdle() { return state_->scheduler.waitIdle(); }
bool Jobs::enqueue(std::move_only_function<void()> fn) {
    State::Submission submission(*state_);
    if (!submission.allowed()) return false;
    state_->scheduler.push(std::move(fn));
    return true;
}

Status Jobs::close() {
    if (workerIndex() < workerCount()) return fail("Cannot close a job queue from its worker");
    state_->accepting = false;
    while (auto count = state_->submissions.load()) state_->submissions.wait(count);
    return waitIdle();
}

bool Jobs::adaptive() const noexcept { return state_->mode.load(std::memory_order_relaxed) & 1; }

void Jobs::setAdaptive(bool enabled) noexcept {
    if (enabled != adaptive()) state_->mode.store(generation(enabled), std::memory_order_relaxed);
}

Jobs::Dispatch Jobs::lastDispatch() const noexcept {
    return history.lastPool == state_->mode.load(std::memory_order_relaxed) ? history.last : Dispatch{};
}

Jobs::Plan Jobs::choose(std::size_t count, std::size_t grain, std::uintptr_t key) const noexcept {
    const auto pool = state_->mode.load(std::memory_order_relaxed);
    const auto workers = workerCount();
    const auto available = grain ? detail::blockCount(count, grain) : count;
    detail::DispatchPolicy* profile{};
    if ((pool & 1) && workers > 1 && available > workers && workerIndex() == workers)
        profile = history.get(pool, key, count, grain, workers);
    const auto width = profile ? profile->participants() : workers;
    if (!grain) grain = detail::defaultGrain(count, width);
    const auto blocks = detail::blockCount(count, grain);
    history.lastPool = pool;
    history.last = {std::min(blocks, width), grain};
    return {history.last, blocks, profile};
}

Status Jobs::execute(Plan plan, Threading::IndexTask fn) {
    State::Submission submission(*state_);
    if (!submission.allowed()) return fail("Job queue is closed");
    using Clock = std::chrono::steady_clock;
    const auto start = plan.profile ? Clock::now() : Clock::time_point{};
    auto result = state_->scheduler.parallelFor(plan.blocks, fn, 1, plan.dispatch.participants);
    if (plan.profile && result) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        plan.profile->observe(elapsed.count());
    }
    return result;
}

}
