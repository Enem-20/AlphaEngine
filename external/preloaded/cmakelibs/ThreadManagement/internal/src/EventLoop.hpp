#pragma once

#include "Export.hpp"
#include "IndexTask.hpp"
#include "Task.hpp"
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>

namespace Alpha {

namespace Threading { class WorkQueue; }
class EventLoopImpl;

class ALPHA_THREAD_API EventLoop {
public:
    EventLoop();
    ~EventLoop();

    void push(Threading::Task task);
    void pushEvent(Threading::Task event);
    void execute();
    Threading::Task extract();

private:
    friend class HotThread;
    friend class ThreadManager;
    friend class ThreadScheduler;
    std::unique_ptr<EventLoopImpl> _impl;

    void pushTo(Threading::WorkQueue& target, Threading::Task task);
    void run(std::size_t id, Threading::WorkQueue* inbox, const std::atomic_bool& stop,
             std::size_t intervalMs, const std::function<bool()>& stopCondition);
    void requestExit(std::atomic_bool& stop);
    std::size_t currentThread(std::size_t outside) const noexcept;
    void waitIdle();
    [[nodiscard]] Threading::Status parallelFor(std::size_t workers, std::size_t count, std::size_t grain,
        Threading::IndexTask task);
    [[nodiscard]] Threading::Status parallelFor(std::size_t workers, std::size_t count, std::size_t grain,
        Threading::IndexTask task, std::size_t participants);
};

}
