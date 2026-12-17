#pragma once

#include "EventLoop.hpp"

namespace Alpha {

class ALPHA_THREAD_API MainThread final {
    EventLoop loop_;
    std::size_t id_;
public:
    explicit MainThread(std::size_t id) : id_(id) {}
    std::size_t getId() const noexcept { return id_; }
    void push(std::move_only_function<void()> task) { loop_.push(std::move(task)); }
    void processEvents() { loop_.execute(); }
};

}
