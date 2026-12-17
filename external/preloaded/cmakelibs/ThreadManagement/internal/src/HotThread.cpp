#include "HotThread.hpp"
#include "WorkQueue.hpp"

#include <cerrno>
#include <new>
#include <system_error>
#include <thread>
#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <process.h>
#else
#  include <pthread.h>
#endif

namespace Alpha {

using Threading::Status;
using Threading::fail;

struct HotThread::NativeThread {
    HotThread& owner;
    std::unique_ptr<Threading::WorkQueue> inbox;
    std::size_t intervalMs;
    std::function<bool()> stopCondition;
#ifdef _WIN32
    HANDLE handle;
    static unsigned __stdcall entry(void* context) noexcept {
#else
    pthread_t handle;
    static void* entry(void* context) noexcept {
#endif
        auto& self = *static_cast<NativeThread*>(context);
        auto& thread = self.owner;
        thread._loop.run(thread._id, self.inbox.get(), thread._exitRequested, self.intervalMs, self.stopCondition);
        thread._exitRequested = true;
        return {};
    }
};

HotThread::HotThread() : HotThread(std::hash<std::thread::id>{}(std::this_thread::get_id())) {}

HotThread::HotThread(std::size_t id)
    : _ownedLoop(std::make_unique<EventLoop>()), _loop(*_ownedLoop), _id(id) {}

HotThread::HotThread(std::size_t id, EventLoop& sharedLoop)
    : _loop(sharedLoop), _id(id) {}

HotThread::~HotThread() {
    if (_thread) {
        requestExit();
        join();
    }
}

Status HotThread::execute(std::size_t intervalMs, const std::function<bool()>& stopCondition) {
    if (_thread) return fail("Thread already running");
    _exitRequested = false;
    auto inbox = _ownedLoop ? nullptr : std::make_unique<Threading::WorkQueue>();
    _thread.reset(new (std::nothrow) NativeThread{*this, std::move(inbox), intervalMs, stopCondition, {}});
    if (!_thread) return fail("Cannot allocate worker context");
#ifdef _WIN32
    _thread->handle = reinterpret_cast<HANDLE>(
        _beginthreadex(nullptr, 0, NativeThread::entry, _thread.get(), 0, nullptr));
    const int error = _thread->handle ? 0 : (errno ? errno : EAGAIN);
#else
    const int error = pthread_create(&_thread->handle, nullptr, NativeThread::entry, _thread.get());
#endif
    if (error) {
        _thread.reset();
        return fail("Cannot start worker " + std::to_string(_id) + ": " +
                    std::generic_category().message(error));
    }
    return {};
}

void HotThread::push(std::move_only_function<void()> task) {
    if (!_ownedLoop) _loop.pushTo(*_thread->inbox, std::move(task));
    else _loop.push(std::move(task));
}

std::size_t HotThread::getId() const noexcept {
    return _id;
}

void HotThread::requestExit() {
    _loop.requestExit(_exitRequested);
}

bool HotThread::requestedExit() const noexcept {
    return _exitRequested.load();
}

void HotThread::join() {
    if (!_thread) return;
#ifdef _WIN32
    WaitForSingleObject(_thread->handle, INFINITE);
    CloseHandle(_thread->handle);
#else
    pthread_join(_thread->handle, nullptr);
#endif
    _thread.reset();
}

}
