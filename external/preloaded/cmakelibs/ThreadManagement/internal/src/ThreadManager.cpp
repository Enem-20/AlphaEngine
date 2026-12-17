#include "ThreadManager.hpp"
#include "MainThread.hpp"
#include "HotThread.hpp"

#include <limits>
#include <new>
#include <unordered_map>
#include <vector>

namespace Alpha {

using Threading::Status;
using Threading::fail;

class ThreadManagerImpl {
public:
    EventLoop loop;
    MainThread main;

private:
    std::unordered_map<std::string, std::unique_ptr<HotThread>> _threads;
    std::vector<HotThread*> _threadsById;

public:
    explicit ThreadManagerImpl(std::size_t count) : main(count) {}

    void emplaceThread(std::unique_ptr<HotThread> thread) {
        _threadsById.push_back(thread.get());
        _threads.emplace("thread" + std::to_string(thread->getId()), std::move(thread));
    }

    HotThread* getThreadByName(std::string_view name) {
        auto it = _threads.find(std::string(name));
        return it == _threads.end() ? nullptr : it->second.get();
    }

    HotThread* getThreadById(std::size_t id) {
        return id < _threadsById.size() ? _threadsById[id] : nullptr;
    }

    ~ThreadManagerImpl() {
        for (auto* thread : _threadsById) thread->requestExit();
        for (auto* thread : _threadsById) thread->join();
    }
};

ThreadManager::ThreadManager() = default;
ThreadManager::~ThreadManager() {
    shutdown();
}

Status ThreadManager::initialize(std::size_t workerCount) {
    if (_impl) return fail("Thread manager already initialized");
    if (!workerCount || workerCount > std::numeric_limits<std::ptrdiff_t>::max() / sizeof(HotThread*))
        return fail("Invalid worker count");
    std::unique_ptr<ThreadManagerImpl> pending(new (std::nothrow) ThreadManagerImpl(workerCount));
    if (!pending) return fail("Cannot allocate thread manager");
    for (std::size_t id = 0; id < workerCount; ++id) {
        std::unique_ptr<HotThread> thread(new (std::nothrow) HotThread(id, pending->loop));
        if (!thread) return fail("Cannot allocate worker");
        if (auto status = thread->execute(); !status) return status;
        pending->emplaceThread(std::move(thread));
    }
    _impl = std::move(pending);
    return {};
}

void ThreadManager::shutdown() {
    if (!_impl) return;
    _impl->loop.waitIdle();
    _impl.reset();
}

EventLoop& ThreadManager::loop() const noexcept {
    return _impl->loop;
}

std::size_t ThreadManager::workerCount() const noexcept {
    return _impl ? _impl->main.getId() : 0;
}

HotThread* ThreadManager::getThreadByName(std::string_view name) const {
    return _impl ? _impl->getThreadByName(name) : nullptr;
}

HotThread* ThreadManager::getThreadById(std::size_t id) const noexcept {
    return _impl ? _impl->getThreadById(id) : nullptr;
}

MainThread* ThreadManager::mainThread() const noexcept {
    return _impl ? &_impl->main : nullptr;
}

}
