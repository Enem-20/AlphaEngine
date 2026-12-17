#pragma once

#include "Export.hpp"
#include "Result.hpp"
#include <cstddef>
#include <memory>
#include <string_view>

namespace Alpha {

class EventLoop;
class HotThread;
class MainThread;
class ThreadManagerImpl;

class ALPHA_THREAD_API ThreadManager {
public:
    ThreadManager();
    ~ThreadManager();

    [[nodiscard]] Threading::Status initialize(std::size_t workerCount);
    void shutdown();

    std::size_t workerCount() const noexcept;
    HotThread* getThreadByName(std::string_view name) const;
    HotThread* getThreadById(std::size_t id) const noexcept;
    MainThread* mainThread() const noexcept;

private:
    friend class ThreadScheduler;
    EventLoop& loop() const noexcept;
    std::unique_ptr<ThreadManagerImpl> _impl;
};

}
