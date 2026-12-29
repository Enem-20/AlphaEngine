#pragma once

#include <array>
#include <bit>
#include <cmath>

namespace Alpha::Engine::FixedMath {

template<unsigned Fraction>
constexpr int fromFloat(float value) noexcept {
    static_assert(Fraction < 24);
    const unsigned bits = std::bit_cast<unsigned>(value);
    const unsigned exponent = (bits >> 23) & 255;
    const unsigned mantissa = (bits & 0x7fffff) | 0x800000;
    constexpr unsigned bias = 150 - Fraction;
    if (exponent < bias - 23) return 0;
    if (exponent > bias + 7) return bits >> 31 ? -0x7fffffff : 0x7fffffff;
    const int magnitude = exponent <= bias ? mantissa >> (bias - exponent) : mantissa << (exponent - bias);
    return bits >> 31 ? -magnitude : magnitude;
}

namespace internal {
#if ALPHA_PS1
inline constexpr auto byteLog = [] {
    std::array<unsigned char, 256> table{};
    for (unsigned i = 1; i < table.size(); ++i) table[i] = std::bit_width(i) - 1;
    return table;
}();
#endif

constexpr unsigned highestBit(unsigned magnitude) noexcept {
#if ALPHA_PS1
    if (magnitude < 0x10000)
        return magnitude < 0x100 ? byteLog[magnitude] : 8 + byteLog[magnitude >> 8];
    return magnitude < 0x1000000 ? 16 + byteLog[magnitude >> 16] : 24 + byteLog[magnitude >> 24];
#else
    return std::bit_width(magnitude) - 1;
#endif
}
}

template<unsigned Fraction>
constexpr float toFloat(int value) noexcept {
    static_assert(Fraction < 24);
    if (!value) return 0;
    const unsigned magnitude = value < 0 ? 0u - unsigned(value) : unsigned(value);
    const unsigned top = internal::highestBit(magnitude);
    const unsigned mantissa = (magnitude << (31 - top)) >> 8;
    return std::bit_cast<float>((unsigned(value) & 0x80000000u) | ((top + 127 - Fraction) << 23) |
                                (mantissa & 0x7fffffu));
}

namespace internal {
template<unsigned Divisor, unsigned Maximum, unsigned Shift>
constexpr unsigned quotient(unsigned value) noexcept {
    constexpr auto unit = 1ull << Shift;
    constexpr auto multiplier = (unit + Divisor - 1) / Divisor;
    static_assert(multiplier <= 0xffffffffu);
    static_assert((multiplier * Divisor - unit) * Maximum < unit);
    return unsigned((value * multiplier) >> Shift);
}
}

constexpr unsigned phaseFromDegrees(float degrees) noexcept {
    const unsigned bits = std::bit_cast<unsigned>(degrees);
    const auto absolute = std::bit_cast<float>(bits & 0x7fffffffu);
    unsigned scaled;
    if ((bits & 0x7fffffffu) < std::bit_cast<unsigned>(0x1p21f)) {
        scaled = unsigned(fromFloat<9>(absolute));
    } else {
        const auto quarters = unsigned(fromFloat<2>(absolute));
        constexpr unsigned turn = 360 * 4;
        const auto turns = internal::quotient<turn, 0x7fffffffu, 42>(quarters);
        scaled = (quarters - turns * turn) << 7;
    }
    constexpr unsigned divisor = (360u << 9) / 4096;
    const auto phase = internal::quotient<divisor, (1u << 30) + divisor, 34>(scaled + divisor / 2);
    return bits >> 31 ? 0u - phase : phase;
}

inline constexpr auto sineTable = [] {
    std::array<short, 1025> values{};
    double s = 0, c = 1;
    for (auto& sample : values) {
        sample = short(s * 4096 + (s < 0 ? -.5 : .5));
        const double next = s * .9999988234517019 + c * .0015339801862847655;
        c = c * .9999988234517019 - s * .0015339801862847655;
        s = next;
    }
    return values;
}();

constexpr int sin12(unsigned phase) noexcept {
    const unsigned half = phase & 2047;
    const int value = sineTable[half > 1024 ? 2048 - half : half];
    return phase & 2048 ? -value : value;
}
constexpr int cos12(unsigned phase) noexcept { return sin12(phase + 1024); }

// CORDIC vectoring for the PS1's software atan2. The final rotation
// is bounded by atan(2^-37). The constants are round(atan(2^-i) * 2^48),
// equal to 2^(48-i) from i = 16. That leaves over 6000 units of margin
// in the interval below for fixed-point truncation and table rounding.
inline float heading(float y, float x) {
    const auto precise = [&] { return float(std::atan2(double(y), double(x))); };
    constexpr long long angles[]{
        221069929750889, 130505199945453, 68955363498242, 35002819193903,
        17569333089919, 8793231387230, 4397688649582, 2198978517948,
        1099506035422, 549755114839, 274877819563, 137438942549,
        68719475371, 34359738197, 17179869163, 8589934589
    };
    constexpr long long pi = 884279719003555;
    const unsigned a = std::bit_cast<unsigned>(x), b = std::bit_cast<unsigned>(y);
    const unsigned ax = a & 0x7fffffffu, ay = b & 0x7fffffffu;
    const unsigned big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    if (small < 0x800000u || big >= 0x7f800000u || (big >> 23) - (small >> 23) > 30) return precise();
    // Align both significands without dropping bits. The larger one
    // starts at bit 55, leaving ample headroom for the CORDIC gain.
    const auto scale = [&](unsigned n) {
        return static_cast<long long>((n & 0x7fffff) | 0x800000) << (32 - ((big >> 23) - (n >> 23)));
    };
    long long u = scale(ax), v = scale(ay), angle{};
    for (unsigned i = 0; i < 38; ++i) {
        const auto step = i < 16 ? angles[i] : (1ll << (48 - i));
        const auto dx = v >> i, dy = u >> i;
        if (v > 0) {
            u += dx; v -= dy; angle += step;
        } else {
            u -= dx; v += dy; angle -= step;
        }
    }
    if (a >> 31) angle = pi - angle;
    // Only use the result if *every* angle in the interval rounds to
    // the same float. Boundaries and special inputs retain libm behaviour.
    const float lo = float(angle - 8192), hi = float(angle + 8192);
    if (lo != hi) return precise();
    return b >> 31 ? -lo * 0x1p-48f : lo * 0x1p-48f;
}

}
