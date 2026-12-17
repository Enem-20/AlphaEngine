#include "EventLoop.hpp"
#include "WorkQueue.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <list>
#include <thread>

namespace Alpha {
namespace Threading {

static_assert(std::atomic_size_t::is_always_lock_free);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

struct Batch {
    const std::size_t count;
    const std::size_t grain;
    const std::size_t tickets;
    Threading::IndexTask task;
    alignas(64) std::atomic_size_t next{};
    alignas(64) std::atomic_size_t remaining;
    std::atomic_flag failed{};
    Status result;

    Batch(std::size_t total, std::size_t chunk, std::size_t helpers,
          Threading::IndexTask fn)
        : count(total), grain(chunk), tickets(helpers), task(fn), remaining(total) {}

    bool participate(const WorkQueue& queue, const WorkQueue* inbox,
                     const std::atomic_size_t& outstanding, bool nested = false) {
        std::size_t processed = 0;
        unsigned chunks = 0;
        auto begin = next.load(std::memory_order_relaxed);
        while (begin < count) {
            const auto end = begin + std::min(grain, count - begin);
            if (!next.compare_exchange_weak(begin, end, std::memory_order_relaxed)) continue;
            for (auto i = begin; i < end; ++i) {
                if (auto status = task(i); !status && !failed.test_and_set(std::memory_order_relaxed))
                    result = std::move(status);
            }
            processed += end - begin;
            if (!nested && ++chunks % 4 == 0 &&
                outstanding.load(std::memory_order_relaxed) > tickets &&
                (queue.competing() || (inbox && inbox->inboxReady()))) break;
            begin = next.load(std::memory_order_relaxed);
        }
        if (processed && remaining.fetch_sub(processed, std::memory_order_release) == processed) {
            remaining.notify_one();
            return false;
        }
        return next.load(std::memory_order_relaxed) < count;
    }
};

}

using Threading::Status;
using Threading::fail;
using Threading::Work;
using Threading::WorkQueue;

class EventLoopImpl {
    static inline thread_local EventLoopImpl* _current = nullptr;
    static inline thread_local std::size_t _currentThread = 0;
    WorkQueue _queue;
    WorkQueue _events;
    std::list<std::move_only_function<void()>> _repeatable;
    alignas(64) std::atomic_size_t _outstanding{};
    alignas(64) std::atomic<std::uint32_t> _generation{};

    void wake(std::size_t tickets = 1) {
        _generation.fetch_add(1, std::memory_order_release);
        for (std::size_t i = 0; i < tickets; ++i) _generation.notify_one();
    }

    void wakeAll() {
        _generation.fetch_add(1, std::memory_order_release);
        _generation.notify_all();
    }

    void finish() {
        if (_outstanding.fetch_sub(1, std::memory_order_acq_rel) == 1)
            _outstanding.notify_all();
    }

    static void waitForZero(std::atomic_size_t& counter) {
        auto left = counter.load(std::memory_order_acquire);
        while (left) {
            counter.wait(left, std::memory_order_acquire);
            left = counter.load(std::memory_order_acquire);
        }
    }

    bool take(Work& work, WorkQueue::Consumer& shared, WorkQueue* inbox, bool& preferInbox) {
        if (preferInbox && inbox && inbox->inboxReady() && inbox->pop(work)) {
            preferInbox = false;
            return true;
        }
        if (shared.pop(work)) {
            preferInbox = true;
            return true;
        }
        if (!preferInbox && inbox && inbox->inboxReady() && inbox->pop(work)) return true;
        return false;
    }

public:
    void push(std::move_only_function<void()> task, WorkQueue* target = nullptr) {
        if (!task) return;
        _outstanding.fetch_add(1, std::memory_order_relaxed);
        (target ? *target : _queue).push({std::move(task), {}});
        if (target) wakeAll();
        else wake();
    }

    void pushEvent(std::move_only_function<void()> event) {
        if (event) _events.push({std::move(event), {}});
    }

    std::move_only_function<void()> extract() {
        Work work;
        if (!_queue.pop(work)) return {};
        finish();
        return std::move(work.single);
    }

    void execute() {
        while (auto task = extract()) task();
        Work event;
        while (_events.pop(event)) {
            _repeatable.emplace_back();
            _repeatable.back().swap(event.single);
        }
        std::list<std::move_only_function<void()>> active;
        active.splice(active.end(), _repeatable);
        for (auto& fn : active) fn();
        _repeatable.splice(_repeatable.begin(), active);
    }

    void run(std::size_t id, WorkQueue* inbox, const std::atomic_bool& stop,
             std::size_t intervalMs, const std::function<bool()>& stopCondition) {
        _current = this;
        _currentThread = id;
        WorkQueue::Consumer shared(_queue);
        bool preferInbox = true;
        using Clock = std::chrono::steady_clock;
        auto checkAt = Clock::now();
        bool exit = false;
        for (;;) {
            const auto seen = _generation.load(std::memory_order_acquire);
            if (stopCondition && !exit && Clock::now() >= checkAt) {
                exit = stopCondition();
                checkAt = Clock::now() + std::chrono::milliseconds(intervalMs ? intervalMs : 1);
            }
            const bool stopping = stop.load(std::memory_order_acquire) || exit;
            Work work;
            if (!take(work, shared, inbox, preferInbox)) {
                if (stopping) break;
                if (stopCondition) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } else {
                    _generation.wait(seen, std::memory_order_acquire);
                }
                continue;
            }
            if (work.batch) {
                if (work.batch->participate(_queue, inbox, _outstanding)) {
                    _queue.push(std::move(work));
                    wake();
                    continue;
                }
                work.batch.reset();
            } else {
                work.single();
                work.single = nullptr;
            }
            finish();
        }
        _current = nullptr;
    }

    void requestExit(std::atomic_bool& stop) {
        stop.store(true, std::memory_order_release);
        wakeAll();
    }

    std::size_t currentThread(std::size_t outside) const noexcept {
        return _current == this ? _currentThread : outside;
    }

    void waitIdle() { waitForZero(_outstanding); }

    Status parallelFor(std::size_t workers, std::size_t count, std::size_t grain,
                       Threading::IndexTask task, std::size_t participants) {
        if (!participants) return fail("parallelFor requires a positive participant limit");
        if (!grain) return fail("parallelFor requires a positive grain");
        if (!count) return {};
        if (!task) return fail("Missing parallelFor callback");

        const bool nested = _current == this;
        const auto width = std::min({workers, participants, 1 + (count - 1) / grain});
        const auto tickets = width - std::size_t(nested);
        if (!tickets) {
            Status result;
            for (std::size_t i = 0; i < count; ++i) {
                if (auto status = task(i); !status && result) result = std::move(status);
            }
            return result;
        }

        auto batch = std::make_shared<Threading::Batch>(count, grain, tickets, task);
        _outstanding.fetch_add(tickets, std::memory_order_relaxed);
        _queue.pushBatch(batch, tickets);
        if (width == workers) wakeAll();
        else wake(tickets);
        if (nested) batch->participate(_queue, nullptr, _outstanding, true);
        waitForZero(batch->remaining);
        return std::move(batch->result);
    }
};

EventLoop::EventLoop() : _impl(std::make_unique<EventLoopImpl>()) {}
EventLoop::~EventLoop() = default;

void EventLoop::push(std::move_only_function<void()> task) { _impl->push(std::move(task)); }
void EventLoop::pushEvent(std::move_only_function<void()> event) { _impl->pushEvent(std::move(event)); }
void EventLoop::execute() { _impl->execute(); }
std::move_only_function<void()> EventLoop::extract() { return _impl->extract(); }

void EventLoop::pushTo(WorkQueue& target, std::move_only_function<void()> task) {
    _impl->push(std::move(task), &target);
}

void EventLoop::run(std::size_t id, WorkQueue* inbox, const std::atomic_bool& stop,
                    std::size_t intervalMs, const std::function<bool()>& stopCondition) {
    _impl->run(id, inbox, stop, intervalMs, stopCondition);
}

void EventLoop::requestExit(std::atomic_bool& stop) { _impl->requestExit(stop); }

std::size_t EventLoop::currentThread(std::size_t outside) const noexcept {
    return _impl->currentThread(outside);
}

void EventLoop::waitIdle() { _impl->waitIdle(); }

Status EventLoop::parallelFor(std::size_t workers, std::size_t count, std::size_t grain,
                              Threading::IndexTask task) {
    return _impl->parallelFor(workers, count, grain, task, workers);
}

Status EventLoop::parallelFor(std::size_t workers, std::size_t count, std::size_t grain,
                               Threading::IndexTask task, std::size_t participants) {
    return _impl->parallelFor(workers, count, grain, task, participants);
}

}
