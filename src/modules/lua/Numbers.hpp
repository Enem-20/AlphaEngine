#pragma once
#include <cmath>
#include <cstdint>

namespace Alpha::Engine::LuaBindings {
inline constexpr std::int64_t exactInteger = 1LL << 53;

inline bool fitsInteger(std::int64_t value) {
    return value >= -exactInteger && value <= exactInteger;
}

inline bool isInteger(double value) {
    return std::abs(value) <= exactInteger && std::trunc(value) == value;
}
}
