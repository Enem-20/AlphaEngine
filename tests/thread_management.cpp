#include "Check.hpp"
#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/ThreadManagement/MainThread.hpp>
#include <Alpha/ThreadManagement/ThreadScheduler.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <latch>
#include <limits>
#include <thread>

namespace {

void addressedWork() {
    Alpha::ThreadScheduler scheduler;
    CHECK_ERROR(scheduler.initialize(std::numeric_limits<std::size_t>::max()));
    MUST(scheduler.initialize(2));
    auto* first = scheduler.getThreadByName(std::string_view{"thread0:extra", 7});
    CHECK(first && first == scheduler.getThreadById(0));
    std::latch entered(1), resume(1);
    std::atomic_int steps = 0;
    first->push([&] {
        CHECK(scheduler.workerIndex() == 0);
        entered.count_down();
        resume.wait();
    });
    entered.wait();
    first->push([&] {
        CHECK(scheduler.workerIndex() == 0);
        CHECK(++steps == 2);
    });
    scheduler.push([&] {
        CHECK(scheduler.workerIndex() == 1);
        CHECK(++steps == 1);
        resume.count_down();
    });
    MUST(scheduler.waitIdle());
    CHECK(steps == 2);
}

void concurrentRouting() {
    constexpr std::size_t sources = 4, messages = 128, count = sources * messages;
    auto producers = MUST(Alpha::Engine::Jobs::create(sources));
    Alpha::ThreadScheduler scheduler;
    MUST(scheduler.initialize(3));
    auto* held = scheduler.getThreadById(0);
    std::latch entered(1), resume(1), delivered(count * 2);
    std::barrier start(sources);
    std::array<std::atomic_uint, count * 3> visits{};
    std::array<std::size_t, sources> next{};
    held->push([&] {
        entered.count_down();
        resume.wait();
    });
    entered.wait();
    MUST(producers.parallelFor(sources, [&](std::size_t p) {
        start.arrive_and_wait();
        for (std::size_t i = 0; i < messages; ++i) {
            const auto slot = p * messages + i;
            held->push([&, slot, p, i] {
                CHECK(scheduler.workerIndex() == 0);
                CHECK(next[p]++ == i);
                CHECK(++visits[slot] == 1);
            });
            const auto id = 1 + (p + i) % 2;
            scheduler.getThreadById(id)->push([&, slot, id] {
                CHECK(scheduler.workerIndex() == id);
                CHECK(++visits[count + slot] == 1);
                delivered.count_down();
            });
            scheduler.push([&, slot] {
                const auto worker = scheduler.workerIndex();
                CHECK(worker == 1 || worker == 2);
                CHECK(++visits[2 * count + slot] == 1);
                delivered.count_down();
            });
        }
    }));
    delivered.wait();
    for (std::size_t i = 0; i < count; ++i) CHECK(visits[i] == 0);
    resume.count_down();
    MUST(scheduler.waitIdle());
    for (auto& visit : visits) CHECK(visit == 1);
}

void engineAndScheduler() {
    auto jobs = MUST(Alpha::Engine::Jobs::create(3));
    Alpha::ThreadScheduler scheduler;
    MUST(scheduler.initialize(2));
    auto* main = scheduler.mainThread();
    CHECK(main && main->getId() == scheduler.workerCount());
    const auto owner = std::this_thread::get_id();
    std::array<int, 256> results{};
    MUST(jobs.parallelFor(results.size(), [&](std::size_t i) {
        CHECK(jobs.workerIndex() < jobs.workerCount());
        CHECK(scheduler.workerIndex() == scheduler.workerCount());
        const auto id = i % scheduler.workerCount();
        scheduler.getThreadById(id)->push([&, i, id] {
            CHECK(jobs.workerIndex() == jobs.workerCount());
            CHECK(scheduler.workerIndex() == id);
            auto completed = jobs.submit([&] {
                CHECK(jobs.workerIndex() < jobs.workerCount());
                CHECK(scheduler.workerIndex() == scheduler.workerCount());
                return 1;
            });
            const auto value = completed.get();
            main->push([&, i, value] {
                CHECK(std::this_thread::get_id() == owner);
                results[i] += value;
            });
        });
    }));
    MUST(scheduler.waitIdle());
    for (auto value : results) CHECK(value == 0);
    scheduler.processMainThread();
    for (auto value : results) CHECK(value == 1);
}

void mainThreadQueue() {
    Alpha::MainThread main(42);
    static_assert(!std::is_polymorphic_v<Alpha::HotThread> && !std::is_polymorphic_v<Alpha::MainThread>);
    auto& target = main;
    constexpr int count = 33'000;
    int next = 0;
    for (int i = 0; i < count; ++i)
        target.push([&, i] { CHECK(next++ == i); });
    CHECK(next == 0);
    main.processEvents();
    CHECK(next == count);
}

void repeatableEvents() {
    Alpha::EventLoop loop;
    int total = 0;
    loop.pushEvent([&, iteration = 0]() mutable {
        total += ++iteration;
        if (iteration == 1) loop.pushEvent([&] { total += 10; });
    });
    loop.execute();
    CHECK(total == 1);
    loop.execute();
    CHECK(total == 13);
}

}

int main() {
    addressedWork();
    concurrentRouting();
    engineAndScheduler();
    mainThreadQueue();
    repeatableEvents();
}
