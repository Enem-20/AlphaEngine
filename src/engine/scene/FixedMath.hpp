#pragma once

#include <array>
#include <bit>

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

}
