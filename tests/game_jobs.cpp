#include "Check.hpp"
#include <Alpha/Engine/GameJobs.hpp>
#include <memory>
#include <atomic>
#include <thread>

using namespace Alpha::Engine;

template<class Scheduler>
void failureContract(Scheduler& jobs) {
    MUST(jobs.parallelFor(16, [](std::size_t) {}, 4));
    MUST(jobs.parallelFor(0, [](std::size_t) { CHECK(false); }, 2));
    CHECK(jobs.lastDispatch().participants == 0 && jobs.lastDispatch().grain == 2);
    MUST(jobs.parallelForRanges(0, [](auto, auto) { CHECK(false); }, 7));
    CHECK(jobs.lastDispatch().participants == 0 && jobs.lastDispatch().grain == 7);
    std::atomic_int calls{};
    auto indices = jobs.parallelFor(17, [&](std::size_t i) -> Status {
        ++calls;
        if (i == 1) return fail("index");
        return {};
    }, 4);
    CHECK(!indices && indices.error() == "index" && calls == 17);
    calls = 0;
    auto ranges = jobs.parallelForRanges(17, [&](std::size_t first, std::size_t) -> Status {
        ++calls;
        if (!first) return fail("range");
        return {};
    }, 4);
    CHECK(!ranges && ranges.error() == "range" && calls == 5);
    calls = 0;
    auto group = jobs.invokeAll([]() -> Status { return fail("task"); }, [&] { ++calls; });
    CHECK(!group && group.error() == "task" && calls == 1);
}

int main() {
    InlineJobs immediate;
    auto pool = MUST(Jobs::create(3));
    failureContract(immediate);
    failureContract(pool);
    GameJobs jobs;
    CHECK(jobs.workerCount() == 1 && jobs.workerIndex() == 0);
    CHECK(!jobs.adaptive() && !jobs.lastDispatch().participants);
    MUST(jobs.waitIdle());
    MUST(jobs.setAdaptive(false));
    CHECK_ERROR(jobs.setAdaptive(true));

    const auto caller = std::this_thread::get_id();
    unsigned values[17]{};
    MUST(jobs.parallelFor(17, [&](std::size_t i) {
        CHECK(caller == std::this_thread::get_id() && !jobs.workerIndex());
        values[i] = unsigned(i);
    }));
    CHECK(jobs.lastDispatch().participants == 1 && jobs.lastDispatch().grain == 17);
    MUST(jobs.parallelForRanges(17, [&](std::size_t first, std::size_t end) -> Status {
        CHECK(first % 4 == 0 && first < end && end <= 17 && end - first <= 4);
        for (; first < end; ++first) ++values[first];
        return {};
    }, 4));
    CHECK(jobs.lastDispatch().grain == 4);
    for (unsigned i = 0; i < 17; ++i) CHECK(values[i] == i + 1);
    MUST(jobs.parallelFor(0, [](auto) { CHECK(false); }));
    CHECK(!jobs.lastDispatch().participants);
    CHECK_ERROR(jobs.parallelFor(17, [](auto) {}, 0));
    CHECK_ERROR(jobs.parallelForRanges(17, [](auto, auto) {}, 0));
    auto failure = jobs.parallelFor(17, [](auto i) -> Status {
        if (i == 9) return fail("index failure");
        return {};
    }, 3);
    CHECK(!failure && failure.error() == "index failure");
    CHECK_ERROR(jobs.parallelForRanges(1, [](auto, auto) -> Status { return fail("range failure"); }, 1));

    unsigned steps = 0;
    MUST(jobs.invokeAll());
    MUST(jobs.invokeAll([&] { ++steps; }, [&] { return jobs.parallelFor(3, [&](auto) { ++steps; }); }));
    CHECK(steps == 4);
    CHECK_ERROR(jobs.invokeAll([]() -> Status { return fail("task failure"); }));

    auto task = jobs.submit([n = std::make_unique<int>(42)]() mutable { return std::move(n); });
    auto moved = std::move(task);
    CHECK(!task.valid() && moved.valid());
    moved.wait();
    CHECK(*moved.get() == 42 && !moved.valid());
    GameTask<void> finished = jobs.submit([&] { ++steps; });
    MUST(jobs.waitIdle());
    CHECK(steps == 5);
    finished.get();
    CHECK(!finished.valid());
    auto ref = jobs.submit([&]() -> unsigned& { return steps; });
    CHECK(&ref.get() == &steps);
    auto error = jobs.submit([]() -> Status { return fail("submit failure"); }).get();
    CHECK(!error && error.error() == "submit failure");
}
