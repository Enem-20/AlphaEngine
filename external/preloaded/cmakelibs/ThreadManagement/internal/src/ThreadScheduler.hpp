#pragma once

#include "ThreadManager.hpp"
#include "HotThread.hpp"
#include "MainThread.hpp"
#include <functional>

namespace Alpha {

class ALPHA_THREAD_API ThreadScheduler {
public:
    ThreadScheduler();
    ~ThreadScheduler();

    [[nodiscard]] Threading::Status initialize(std::size_t workers = 0);
    void shutdown();
    MainThread* mainThread() const noexcept { return _manager.mainThread(); }
    void processMainThread();
    void execute(std::size_t intervalMs, const std::function<bool()>& exitCondition);

    void push(std::move_only_function<void()> task);
    [[nodiscard]] Threading::Status parallelFor(std::size_t count,
        Threading::IndexTask task);
    [[nodiscard]] Threading::Status parallelFor(std::size_t count,
        Threading::IndexTask task, std::size_t grain);
    [[nodiscard]] Threading::Status parallelFor(std::size_t count,
        Threading::IndexTask task, std::size_t grain,
        std::size_t participants);
    [[nodiscard]] Threading::Status waitIdle();

    std::size_t workerCount() const noexcept;
    std::size_t workerIndex() const noexcept;
    HotThread* getThreadByName(std::string_view name) const;
    HotThread* getThreadById(std::size_t id) const noexcept;

private:
    ThreadManager _manager;
};

}
