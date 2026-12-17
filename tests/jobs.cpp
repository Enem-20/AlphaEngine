#include "Check.hpp"
#include <Alpha/Contracts/DispatchPolicy.hpp>
#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/Contracts/Host.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <latch>
#include <limits>
#include <thread>
#include <vector>
#if defined(__linux__)
#  include <sched.h>
#endif

using namespace Alpha::Engine;

namespace {

void tuning() {
    detail::DispatchPolicy policy(32);
    auto window = [&](std::size_t participants, std::uint64_t elapsed) {
        CHECK(policy.participants() == participants);
        for (int i = 0; i < 5; ++i) policy.observe(i == 1 ? 3 * elapsed : elapsed);
    };
    window(32, 38000);
    window(16, 24000);
    window(8, 12000);
    window(4, 19000);
    window(8, 12500);
    policy.observe(700000);
    window(32, 180000);
    window(16, 320000);
    for (int i = 0; i < 96; ++i) window(32, 170000);
    window(16, 310000);
    window(32, 38000);
    window(32, 38000);
    window(16, 21000);
    window(8, 12000);
    window(4, 11000);
    window(2, 10000);
    window(1, 10100);
    CHECK(policy.participants() == 1);

    auto jobs = MUST(Jobs::create(4));
    CHECK(jobs.adaptive() && jobs.lastDispatch().participants == 0);
    std::array<unsigned, 4096> data{};
    auto update = [&](std::size_t i) { ++data[i]; };
    for (unsigned iteration = 0; iteration < 6; ++iteration) {
        MUST(jobs.parallelFor(data.size(), update));
        auto dispatch = jobs.lastDispatch();
        CHECK(dispatch.participants == (iteration < 5 ? 4 : 2));
        CHECK(dispatch.grain == detail::defaultGrain(data.size(), dispatch.participants));
    }
    MUST(jobs.parallelFor(data.size(), [&](std::size_t i) { ++data[i]; }));
    CHECK(jobs.lastDispatch().participants == 4);
    MUST(jobs.parallelFor(17, update));
    CHECK(jobs.lastDispatch().participants == 4);
    MUST(jobs.parallelFor(data.size(), update, 13));
    CHECK(jobs.lastDispatch().participants == 4 && jobs.lastDispatch().grain == 13);
    jobs.setAdaptive(false);
    CHECK(!jobs.adaptive());
    for (unsigned i = 0; i < 18; ++i) {
        MUST(jobs.parallelFor(data.size(), update));
        CHECK(jobs.lastDispatch().participants == 4);
    }
    jobs.setAdaptive(true);
    MUST(jobs.parallelFor(data.size(), update));
    CHECK(jobs.lastDispatch().participants == 4 && jobs.workerCount() == 4);
    for (std::size_t i = 0; i < data.size(); ++i) CHECK(data[i] == (i < 17 ? 28 : 27));
}

void creation() {
    static_assert(std::is_nothrow_move_constructible_v<Jobs>);
    CHECK_ERROR(Jobs::create(std::numeric_limits<std::size_t>::max()));
    auto pool = Jobs::create();
    CHECK(pool && pool->workerCount() >= 1);
#if defined(__linux__)
    cpu_set_t allowed{};
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0)
        CHECK(pool->workerCount() == static_cast<std::size_t>(CPU_COUNT(&allowed)));
#endif
    auto jobs = std::move(*pool);
    CHECK(jobs.submit([&] { return jobs.workerIndex(); }).get() < jobs.workerCount());
}

void scheduling() {
    auto jobs = MUST(Jobs::create(4));
    CHECK(jobs.workerCount() == 4);
    const auto caller = std::this_thread::get_id();
    auto answer = jobs.submit([caller, n = std::make_unique<int>(42)] {
        CHECK(std::this_thread::get_id() != caller);
        return *n;
    });
    CHECK(answer.get() == 42);

    std::array<std::atomic<int>, 509> hits{};
    MUST(jobs.parallelFor(hits.size(), [&](auto i) { ++hits[i]; }, 7));
    for (auto& hit : hits)
        CHECK(hit == 1);
    MUST(jobs.parallelFor(0, [](auto) { CHECK(false); }));
    MUST(jobs.parallelFor(1, [](auto i) { CHECK(i == 0); }, std::numeric_limits<std::size_t>::max()));
    CHECK_ERROR(jobs.parallelFor(7, [](auto) {}, 0));
}

void ranges() {
    auto jobs = MUST(Jobs::create(4));
    constexpr std::size_t grain = 64, count = 4096 * grain + 7;
    std::vector<unsigned> values(count);
    MUST(jobs.parallelFor(count, [&](std::size_t i) { values[i] = unsigned(i * 2); }));
    auto status = jobs.parallelForRanges(count, [&](std::size_t first, std::size_t last) -> Status {
        CHECK(first % grain == 0 && first < last && last <= count);
        CHECK(last - first == grain || last == count);
        CHECK(jobs.workerIndex() < jobs.workerCount());
        for (auto i = first; i < last; ++i) values[i] += unsigned(i);
        if (first == grain) return fail("range failure");
        return {};
    }, grain);
    CHECK(!status && status.error() == "range failure");
    for (std::size_t i = 0; i < count; ++i) CHECK(values[i] == i * 3);
    MUST(jobs.parallelForRanges(0, [](auto, auto) { CHECK(false); }, 1));
    CHECK_ERROR(jobs.parallelForRanges(1, [](auto, auto) {}, 0));
    constexpr auto limit = std::numeric_limits<std::size_t>::max();
    std::array<std::size_t, 2> lengths{};
    MUST(jobs.parallelForRanges(limit, [&](auto first, auto last) {
        lengths[first != 0] = last - first;
    }, limit - 1));
    CHECK(lengths[0] == limit - 1 && lengths[1] == 1);
}

void nested(std::size_t workers) {
    auto jobs = MUST(Jobs::create(workers));
    std::barrier rendezvous(static_cast<std::ptrdiff_t>(workers));
    std::atomic_size_t count = 0;
    MUST(jobs.parallelFor(workers, [&](auto) {
        rendezvous.arrive_and_wait();
        MUST(jobs.invokeAll(
            [&] { MUST(jobs.parallelFor(101, [&](auto) { ++count; })); },
            [&] { count += jobs.submit([] { return 7; }).get(); }));
    }));
    CHECK(count == workers * 108);
}

void workerIndices() {
    auto jobs = MUST(Jobs::create(4));
    auto other = MUST(Jobs::create(1));
    CHECK(jobs.workerIndex() == jobs.workerCount());
    std::array<std::thread::id, 4> ids{};
    std::barrier rendezvous(4);
    for (int pass = 0; pass < 2; ++pass) {
        std::array<std::atomic_int, 4> seen{};
        MUST(jobs.parallelFor(4, [&](auto) {
            rendezvous.arrive_and_wait();
            const auto index = jobs.workerIndex();
            CHECK(index < jobs.workerCount());
            CHECK(++seen[index] == 1);
            if (!pass) ids[index] = std::this_thread::get_id();
            CHECK(ids[index] == std::this_thread::get_id());
            CHECK(other.workerIndex() == other.workerCount());
            CHECK(jobs.submit([&] { return jobs.workerIndex(); }).get() == index);
        }));
    }
}

void overlappingBatches() {
    auto jobs = MUST(Jobs::create(2));
    std::latch started(1), helped(1);
    std::atomic_int finished = 0;
    int observed = -1;
    MUST(jobs.parallelFor(128, [&](auto i) {
        if (i == 0) {
            MUST(jobs.parallelFor(2, [&](auto j) {
                if (j == 0) {
                    started.count_down();
                    helped.wait();
                } else {
                    observed = finished.load();
                    helped.count_down();
                }
            }));
        } else {
            started.wait();
            ++finished;
        }
    }));
    CHECK(observed >= 0 && observed < 127 && finished == 127);
}

void queuedDuringBatch() {
    auto jobs = MUST(Jobs::create(1));
    std::latch entered(1), resume(1);
    int processed = 0;
    auto producer = std::async(std::launch::async, [&] {
        MUST(jobs.parallelFor(64, [&](auto i) {
            if (i == 0) {
                entered.count_down();
                resume.wait();
            }
            ++processed;
        }));
    });
    entered.wait();
    auto progress = jobs.submit([&] { return processed; });
    resume.count_down();
    producer.get();
    CHECK(progress.get() < 64 && processed == 64);
}

void failureAndRecovery() {
    auto jobs = MUST(Jobs::create(3));
    std::atomic_int calls = 0;
    auto result = jobs.parallelFor(100, [&](auto i) -> Status {
        ++calls;
        if (i % 7 == 0) return fail("job failed");
        return {};
    }, 19);
    CHECK(!result && result.error() == "job failed" && calls == 100);
    auto async = jobs.submit([]() -> Status { return fail("async failure"); }).get();
    CHECK(!async && async.error() == "async failure");
    CHECK_ERROR(jobs.invokeAll([]() -> Status { return fail("nested failure"); }, [] {}));
    MUST(jobs.invokeAll([&] { ++calls; }, [&] { ++calls; }));
    CHECK(calls == 102);
}

void concurrentBatches() {
    constexpr std::size_t producers = 4, rounds = 16, singles = 32, batch = 193;
    auto jobs = MUST(Jobs::create(3));
    std::array<std::atomic_uint, producers * (singles + batch)> visits{};
    std::array<std::future<void>, producers> sources;
    std::barrier phase(producers + 1);
    for (std::size_t p = 0; p < producers; ++p) {
        sources[p] = std::async(std::launch::async, [&, p] {
            const auto base = p * (singles + batch);
            for (std::size_t round = 0; round < rounds; ++round) {
                phase.arrive_and_wait();
                std::array<std::future<std::size_t>, singles> receipts;
                for (std::size_t i = 0; i < singles; ++i) {
                    receipts[i] = jobs.submit([&, slot = base + i] {
                        CHECK(jobs.workerIndex() < jobs.workerCount());
                        CHECK(++visits[slot] == 1);
                        return slot;
                    });
                }
                const bool reject = (p + round) % 2 == 0;
                const auto message = std::to_string(round * producers + p);
                auto result = jobs.parallelFor(batch, [&](std::size_t i) -> Status {
                    CHECK(i < batch && ++visits[base + singles + i] == 1);
                    if (reject && i == 7) return fail(message);
                    return {};
                }, 1 + (p + round) % 13);
                if (reject) CHECK(!result && result.error() == message);
                else CHECK(result);
                for (std::size_t i = 0; i < singles; ++i)
                    CHECK(receipts[i].get() == base + i);
                phase.arrive_and_wait();
            }
        });
    }
    for (std::size_t round = 0; round < rounds; ++round) {
        phase.arrive_and_wait();
        phase.arrive_and_wait();
        MUST(jobs.waitIdle());
        for (auto& visit : visits) CHECK(visit.exchange(0) == 1);
    }
    for (auto& source : sources) source.get();
}

void idleBarrier() {
    auto jobs = MUST(Jobs::create(3));
    std::atomic_int released = 0;
    struct Capture {
        std::atomic_int& released;
        ~Capture() { ++released; }
    };
    auto result = jobs.submit([capture = std::make_unique<Capture>(released)] { return 7; });
    for (int i = 0; i < 50; ++i)
        (void)jobs.submit([capture = std::make_unique<Capture>(released)] {});
    MUST(jobs.waitIdle());
    CHECK(released == 51);
    CHECK(result.get() == 7);
    auto rejected = jobs.submit([&] { return jobs.waitIdle(); });
    MUST(jobs.waitIdle());
    CHECK_ERROR(rejected.get());
}

void shutdown() {
    std::atomic_size_t completed = 0;
    {
        auto jobs = MUST(Jobs::create(2));
        for (int i = 0; i < 100; ++i)
            (void)jobs.submit([&] { MUST(jobs.parallelFor(11, [&](auto) { ++completed; })); });
    }
    CHECK(completed == 1100);
}

}

int main() {
    JobService service{};
    auto unused = [](std::size_t) noexcept { CHECK(false); };
    CHECK(service.parallelFor(0, unused));
    CHECK_ERROR(service.parallelFor(1, unused));
    service.dispatch = [](void*, std::size_t, ParallelTask, void*, std::size_t) noexcept -> Status {
        return fail("scheduler stopped");
    };
    auto failed = service.parallelFor(1, unused);
    CHECK(!failed && failed.error() == "scheduler stopped");
    tuning();
    creation();
    scheduling();
    ranges();
    nested(1);
    nested(4);
    workerIndices();
    overlappingBatches();
    queuedDuringBatch();
    failureAndRecovery();
    concurrentBatches();
    idleBarrier();
    shutdown();
}
