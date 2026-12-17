#pragma once

#include <Alpha/Contracts/Host.hpp>
#include <utility>

namespace Alpha::Engine {

struct RendererLogScope {
    static inline thread_local const Host* current = nullptr;
    const Host* previous;

    explicit RendererLogScope(const Host* host) : previous(std::exchange(current, host)) {}
    ~RendererLogScope() { current = previous; }
};

}
