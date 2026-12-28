#pragma once

#include "DebugWorkspace.hpp"
#include "DebuggerProcess.hpp"
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace Editor {
class DebuggerReaper {
    struct Entry {
        std::unique_ptr<DebuggerProcess> process;
        std::filesystem::path folder;
    };
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Entry> queue_;
    std::jthread worker_;

    void run(std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (changed_.wait(lock, stop, [&] { return !queue_.empty(); })) {
            auto entry = std::move(queue_.front());
            lock.unlock();
            entry.process.reset();
            if (!entry.folder.empty()) DebugWorkspace::cleanup(entry.folder);
            lock.lock();
            queue_.pop_front();
            changed_.notify_all();
        }
    }

  public:
    ~DebuggerReaper() { wait(); }
    void submit(std::unique_ptr<DebuggerProcess> process, std::filesystem::path retiredFolder = {}) {
        if (!process && retiredFolder.empty()) return;
        std::lock_guard lock(mutex_);
        queue_.push_back({std::move(process), std::move(retiredFolder)});
        if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
        changed_.notify_all();
    }
    bool busy() const {
        std::lock_guard lock(mutex_);
        return !queue_.empty();
    }
    void wait() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return queue_.empty(); });
    }
};
}
