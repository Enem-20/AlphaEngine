#pragma once

#include "EventLoop.hpp"

namespace Alpha {

class ALPHA_THREAD_API HotThread {
public:
    HotThread();
    explicit HotThread(std::size_t id);
    ~HotThread();

    [[nodiscard]] Threading::Status execute(std::size_t intervalMs = 100,
        const std::function<bool()>& stopCondition = {});
    void push(std::move_only_function<void()> task);

    std::size_t getId() const noexcept;
    void requestExit();
    bool requestedExit() const noexcept;
    void join();

private:
    friend class ThreadManager;
    HotThread(std::size_t id, EventLoop& sharedLoop);
    struct NativeThread;
    std::unique_ptr<NativeThread> _thread;
    std::unique_ptr<EventLoop> _ownedLoop;

    EventLoop& _loop;
    const std::size_t _id;
    std::atomic_bool _exitRequested = false;
};

}
