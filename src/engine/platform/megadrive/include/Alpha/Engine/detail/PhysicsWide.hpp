#pragma once

namespace Alpha::Engine::MegaDrive::physics_detail {
// Coordinate differences need one more bit than Fixed, and squares of
// differences summed over three axes do not fit a 32-bit accumulator.
using Wide = long long;
using Natural = unsigned long long;

constexpr unsigned root(Natural n) {
    Natural result = 0;
    for (Natural bit = 1ull << 62; bit; bit >>= 2) {
        if (n >= result + bit) {
            n -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
    }
    return unsigned(result);
}

// Positive denominator. Round once after projection, including negative motion.
constexpr int nearest(Wide numerator, Wide denominator) {
    return int((numerator + (numerator < 0 ? -denominator / 2 : denominator / 2)) / denominator);
}
}
