#pragma once

#include <chrono>
#include <cstdint>

namespace Editor {
inline std::uint64_t ticks() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}
}
