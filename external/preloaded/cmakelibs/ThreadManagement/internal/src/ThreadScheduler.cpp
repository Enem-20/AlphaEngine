#include "ThreadScheduler.hpp"
#include "MainThread.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <thread>
#if defined(__linux__)
#  include <cerrno>
#  include <limits>
#  include <sched.h>
#elif defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <memory>
#  include <new>
#endif

namespace Alpha {
namespace {

std::size_t availableProcessors() noexcept {
#if defined(__linux__)
    cpu_set_t local{};
    if (sched_getaffinity(0, sizeof(local), &local) == 0)
        return std::max<std::size_t>(1, CPU_COUNT(&local));
#  if defined(CPU_ALLOC)
    int error = errno;
    for (std::size_t bits = 2 * CPU_SETSIZE;
         error == EINVAL && bits < std::numeric_limits<int>::max(); bits *= 2) {
        auto* mask = CPU_ALLOC(bits);
        if (!mask) break;
        const auto bytes = CPU_ALLOC_SIZE(bits);
        const auto result = sched_getaffinity(0, bytes, mask);
        error = errno;
        const int count = result == 0 ? CPU_COUNT_S(bytes, mask) : 0;
        CPU_FREE(mask);
        if (count > 0) return count;
    }
#  endif
#elif defined(_WIN32)
    const auto process = GetCurrentProcess();
    DWORD_PTR allowed{}, system{};
    const bool haveMask = GetProcessAffinityMask(process, &allowed, &system) && allowed;
    if (haveMask && allowed != system) return std::popcount(allowed);
#  if _WIN32_WINNT >= 0x0601
    USHORT count = GetActiveProcessorGroupCount();
    if (count > 1) {
        std::unique_ptr<USHORT[]> groups(new (std::nothrow) USHORT[count]);
        if (groups && GetProcessGroupAffinity(process, &count, groups.get()) && count > 1) {
            std::size_t total = 0;
            for (USHORT i = 0; i < count; ++i) total += GetActiveProcessorCount(groups[i]);
            if (total) return total;
        }
    }
#  endif
    if (haveMask) return std::popcount(allowed);
#endif
    return std::max(1u, std::thread::hardware_concurrency());
}

}

using Threading::Status;
using Threading::fail;

ThreadScheduler::ThreadScheduler() = default;
ThreadScheduler::~ThreadScheduler() = default;

Status ThreadScheduler::initialize(std::size_t workers) {
    return _manager.initialize(workers ? workers : availableProcessors());
}

void ThreadScheduler::shutdown() {
    _manager.shutdown();
}

void ThreadScheduler::processMainThread() {
    if (auto* main = _manager.mainThread()) main->processEvents();
}

void ThreadScheduler::execute(std::size_t intervalMs, const std::function<bool()>& exitCondition) {
    if (!exitCondition) return;
    while (!exitCondition()) {
        processMainThread();
        std::this_thread::sleep_for(std::chrono::milliseconds(intervalMs ? intervalMs : 1));
    }
}

void ThreadScheduler::push(std::move_only_function<void()> task) {
    if (!task) return;
    if (!workerCount() || workerIndex() < workerCount()) task();
    else _manager.loop().push(std::move(task));
}

Status ThreadScheduler::parallelFor(std::size_t count,
        Threading::IndexTask task) {
    const auto target = count / std::max<std::size_t>(1, workerCount()) / 8;
    return parallelFor(count, task, std::bit_floor(std::max<std::size_t>(1, target)));
}

Status ThreadScheduler::parallelFor(std::size_t count,
        Threading::IndexTask task, std::size_t grain) {
    if (!workerCount()) return fail("Thread scheduler not initialized");
    return _manager.loop().parallelFor(workerCount(), count, grain, task);
}

Status ThreadScheduler::parallelFor(std::size_t count,
        Threading::IndexTask task, std::size_t grain, std::size_t participants) {
    if (!workerCount()) return fail("Thread scheduler not initialized");
    return _manager.loop().parallelFor(workerCount(), count, grain, task, participants);
}

Status ThreadScheduler::waitIdle() {
    if (workerIndex() < workerCount())
        return fail("A worker cannot wait for its own pool to become idle");
    if (workerCount()) _manager.loop().waitIdle();
    return {};
}

std::size_t ThreadScheduler::workerCount() const noexcept {
    return _manager.workerCount();
}

std::size_t ThreadScheduler::workerIndex() const noexcept {
    const auto count = workerCount();
    return count ? _manager.loop().currentThread(count) : count;
}

HotThread* ThreadScheduler::getThreadByName(std::string_view name) const {
    return _manager.getThreadByName(name);
}

HotThread* ThreadScheduler::getThreadById(std::size_t id) const noexcept {
    return _manager.getThreadById(id);
}

}
