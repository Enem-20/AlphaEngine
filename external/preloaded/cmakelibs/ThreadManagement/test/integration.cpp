#include <Alpha/ThreadManagement/EventLoop.hpp>
#include <Alpha/ThreadManagement/HotThread.hpp>
#include <Alpha/ThreadManagement/MainThread.hpp>
#include <Alpha/ThreadManagement/Task.hpp>
#include <Alpha/ThreadManagement/ThreadManager.hpp>
#include <Alpha/ThreadManagement/ThreadScheduler.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <latch>
#include <memory>
#include <thread>
#include <type_traits>
#if defined(__linux__)
#  include <sched.h>
#elif defined(_WIN32)
#  include <bit>
#  include <windows.h>
#endif

namespace {

#define REQUIRE(expr) do { \
    if (!(expr)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        std::abort(); \
    } \
} while (false)

using Alpha::Threading::Status;

void taskOwnership() {
    using Alpha::Threading::Task;
    static_assert(!std::is_copy_constructible_v<Task> && std::is_nothrow_move_constructible_v<Task>);
    void (*nullTask)() = nullptr;
    REQUIRE(!Task{nullTask});
    int sum{};
    Task small{[value = std::make_unique<int>(2), &sum] { sum += *value; }};
    struct alignas(64) Large {
        std::unique_ptr<int> value;
        int* sum;
        void operator()() { *sum += *value; }
    };
    Task large{Large{std::make_unique<int>(5), &sum}};
    small.swap(large);
    small();
    REQUIRE(sum == 5);
    Task active{std::move(large)};
    active();
    REQUIRE(sum == 7);
    active = std::move(small);
    Task pending;
    active.swap(pending);
    REQUIRE(!active && pending);
    pending();
    REQUIRE(sum == 12);
}

void standalone() {
    Alpha::EventLoop loop;
    int calls = 0, events = 0;
    REQUIRE(!loop.extract());
    loop.push([&] { ++calls; });
    auto first = loop.extract();
    REQUIRE(first && !loop.extract());
    first();
    loop.pushEvent([&] { ++events; });
    loop.push([&] { ++calls; });
    loop.execute();
    loop.execute();
    REQUIRE(calls == 2 && events == 2);

    const auto owner = std::this_thread::get_id();
    std::latch done{1};
    Alpha::HotThread worker(42);
    REQUIRE(worker.execute());
    worker.push([&] {
        REQUIRE(std::this_thread::get_id() != owner);
        done.count_down();
    });
    done.wait();
    worker.requestExit();
    worker.join();
    REQUIRE(worker.requestedExit());

    unsigned drained = 0;
    for (unsigned n = 1; n <= 16; ++n) {
        REQUIRE(worker.execute());
        worker.push([&] { ++drained; });
        worker.requestExit();
        worker.join();
        REQUIRE(drained == n);
    }
}

void affinity() {
    Alpha::ThreadScheduler pool;
    REQUIRE(!pool.getThreadByName("mainThread"));
    REQUIRE(pool.initialize(3));
    REQUIRE(!pool.initialize(1));
    REQUIRE(pool.workerCount() == 3 && pool.workerIndex() == 3);
    auto* main = pool.mainThread();
    REQUIRE(main && main->getId() == 3 && !pool.getThreadById(3));
    REQUIRE(!pool.getThreadByName("missing") && !pool.getThreadById(4));

    Alpha::ThreadManager other;
    REQUIRE(other.initialize(1));
    REQUIRE(other.mainThread()->getId() == 1 && !other.getThreadById(1));
    REQUIRE(other.getThreadByName("thread0") == other.getThreadById(0));
    REQUIRE(other.getThreadById(0) && other.getThreadById(0) != pool.getThreadById(0));
    other.shutdown();

    const auto owner = std::this_thread::get_id();
    std::latch together{3};
    std::size_t delivered = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        auto* worker = pool.getThreadById(i);
        REQUIRE(worker && worker->getId() == i);
        worker->push([&, i] {
            REQUIRE(pool.workerIndex() == i);
            together.arrive_and_wait();
            main->push([&] {
                REQUIRE(std::this_thread::get_id() == owner);
                ++delivered;
            });
        });
    }
    REQUIRE(pool.waitIdle());
    REQUIRE(delivered == 0);
    pool.processMainThread();
    REQUIRE(delivered == 3);
}

void batches() {
    Alpha::ThreadScheduler pool;
    std::array<std::atomic_uint, 257> visits{};
    const auto task = [&](std::size_t i) -> Status {
        REQUIRE(i < visits.size() && pool.workerIndex() < pool.workerCount());
        ++visits[i];
        if (i == 73) return Alpha::Threading::fail("test failure");
        return {};
    };
    REQUIRE(!pool.parallelFor(1, task));
    REQUIRE(pool.initialize(3));
    REQUIRE(pool.parallelFor(0, task));
    REQUIRE(!pool.parallelFor(1, task, 0));
    auto result = pool.parallelFor(visits.size(), task, 7);
    REQUIRE(!result && result.error() == "test failure");
    for (const auto& count : visits) REQUIRE(count == 1);
}

void limitedBatches() {
    Alpha::ThreadScheduler pool;
    constexpr std::size_t workers = 6;
    const auto noOp = [](std::size_t) -> Status { return {}; };
    REQUIRE(!pool.parallelFor(1, noOp, 1, 1));
    REQUIRE(pool.initialize(workers));
    REQUIRE(!pool.parallelFor(1, noOp, 1, 0));
    REQUIRE(!pool.parallelFor(1, noOp, 0, 1));
    REQUIRE(!pool.parallelFor(1, {}, 1, 1));
    REQUIRE(!pool.parallelFor(1, std::function<Status(std::size_t)>{}, 1, 1));
    REQUIRE(pool.parallelFor(3, +[](std::size_t) -> Status { return {}; }, 1, 1));
    REQUIRE(pool.parallelFor(1, [value = std::make_unique<int>(5)](std::size_t) -> Status {
        REQUIRE(*value == 5);
        return {};
    }, 1, 1));
    REQUIRE(pool.parallelFor(0, noOp, 1, 1));

    constexpr std::size_t grain = 5;
    for (std::size_t limit : {1u, 2u, 4u, 12u}) {
        const auto width = limit < workers ? limit : workers;
        std::array<std::atomic_uint, 257> visits{};
        std::atomic_size_t active{};
        std::latch together(static_cast<std::ptrdiff_t>(width));
        auto status = pool.parallelFor(visits.size(), [&](std::size_t i) -> Status {
            REQUIRE(pool.workerIndex() < workers);
            REQUIRE(++active <= width);
            if (i < grain * width && i % grain == 0) together.arrive_and_wait();
            REQUIRE(++visits[i] == 1);
            --active;
            if (i == 47) return Alpha::Threading::fail("limited failure");
            return {};
        }, grain, limit);
        REQUIRE(!status && status.error() == "limited failure");
        REQUIRE(!active && pool.workerCount() == workers);
        for (const auto& count : visits) REQUIRE(count == 1);
    }

    std::latch entered(1), resume(1);
    pool.push([&] {
        const auto worker = pool.workerIndex();
        REQUIRE(pool.parallelFor(31, [&](std::size_t i) -> Status {
            REQUIRE(pool.workerIndex() == worker);
            if (i == 0) {
                entered.count_down();
                resume.wait();
            }
            return {};
        }, 1, 1));
    });
    entered.wait();
    std::latch others(workers - 1);
    REQUIRE(pool.parallelFor(workers - 1, [&](std::size_t) -> Status {
        others.arrive_and_wait();
        return {};
    }, 1, workers - 1));
    resume.count_down();
    REQUIRE(pool.waitIdle());
}

void nested() {
    Alpha::ThreadScheduler pool;
    REQUIRE(pool.initialize(1));
    std::atomic_uint completed{};
    pool.push([&] {
        REQUIRE(!pool.waitIdle());
        pool.push([&] { ++completed; });
        REQUIRE(completed == 1);
        REQUIRE(pool.parallelFor(10, [&](std::size_t) -> Status {
            REQUIRE(pool.workerIndex() == 0);
            ++completed;
            return {};
        }, 3));
    });
    REQUIRE(pool.waitIdle());
    REQUIRE(completed == 11);
    for (int i = 0; i < 128; ++i) pool.push([&] { ++completed; });
    pool.shutdown();
    REQUIRE(completed == 139);
    REQUIRE(!pool.getThreadById(0));
    REQUIRE(pool.initialize());
    REQUIRE(pool.workerCount() >= 1);
#if defined(__linux__)
    cpu_set_t allowed{};
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0)
        REQUIRE(pool.workerCount() == static_cast<std::size_t>(CPU_COUNT(&allowed)));
#elif defined(_WIN32) && _WIN32_WINNT >= 0x0601
    DWORD_PTR allowed{}, system{};
    if (GetActiveProcessorGroupCount() == 1 && GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
        REQUIRE(pool.workerCount() == static_cast<std::size_t>(std::popcount(allowed)));
#endif
}

void concurrentDelivery() {
    constexpr std::size_t participants = 4, messages = 1024;
    Alpha::ThreadScheduler pool;
    REQUIRE(pool.initialize(participants));
    std::array<Alpha::HotThread, participants> producers;
    std::array<std::atomic_uint, participants * messages> hits{};
    std::barrier start(participants), consumers(participants);
    std::latch posted(participants);
    for (std::size_t p = 0; p < participants; ++p) {
        REQUIRE(producers[p].execute());
        producers[p].push([&, p] {
            start.arrive_and_wait();
            for (std::size_t i = 0; i < messages; ++i) {
                pool.push([&, i, slot = p * messages + i] {
                    REQUIRE(pool.workerIndex() < participants);
                    REQUIRE(++hits[slot] == 1);
                    if (i == 0) consumers.arrive_and_wait();
                });
            }
            posted.count_down();
        });
    }
    posted.wait();
    for (auto& producer : producers) {
        producer.requestExit();
        producer.join();
    }
    REQUIRE(pool.waitIdle());
    for (auto& count : hits) REQUIRE(count == 1);
}

void restartAndDrain() {
    constexpr std::size_t width = 4, batch = 37, rounds = 8;
    Alpha::ThreadScheduler pool;
    for (std::size_t generation = 0; generation < 12; ++generation) {
        const auto workers = 1 + generation % width;
        REQUIRE(pool.initialize(workers));
        std::barrier together(static_cast<std::ptrdiff_t>(workers));
        std::array<std::atomic_uint, width * batch> visits{};
        for (std::size_t round = 0; round < rounds; ++round) {
            for (std::size_t id = 0; id < workers; ++id) {
                auto* worker = pool.getThreadById(id);
                REQUIRE(worker);
                worker->push([&, id] {
                    REQUIRE(pool.workerIndex() == id);
                    together.arrive_and_wait();
                    auto status = pool.parallelFor(batch, [&](std::size_t i) -> Status {
                        REQUIRE(i < batch && ++visits[id * batch + i] == 1);
                        if (i == 0) return Alpha::Threading::fail("nested failure");
                        return {};
                    }, 3);
                    REQUIRE(!status && status.error() == "nested failure");
                });
            }
            if (round + 1 == rounds) pool.shutdown();
            else REQUIRE(pool.waitIdle());
            for (std::size_t i = 0; i < workers * batch; ++i)
                REQUIRE(visits[i].exchange(0) == 1);
        }
        REQUIRE(pool.workerCount() == 0 && !pool.getThreadById(0));
    }
}

}

int main() {
    taskOwnership();
    standalone();
    affinity();
    batches();
    limitedBatches();
    nested();
    concurrentDelivery();
    restartAndDrain();
}
