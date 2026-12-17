#pragma once

#if ALPHA_PS1
extern "C" {
#include <psxgte.h>
}
#else
#include <cmath>
#endif

namespace Alpha::Engine::GameMath {

inline double sin(double radians) noexcept {
#if ALPHA_PS1
    constexpr double turnsPerRadian = 1.0 / 6.283185307179586;
    const double turns = radians * turnsPerRadian;
    if (!(turns > -0x1p52 && turns < 0x1p52)) return 0;
    const auto phase = int((turns - static_cast<long long>(turns)) * 131072);
    return hisin(phase) * (1.0 / 4096);
#else
    return std::sin(radians);
#endif
}

}
