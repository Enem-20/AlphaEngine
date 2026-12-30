#pragma once

#include <array>
#include <bit>
#include <cmath>

namespace Alpha::Engine::FixedMath {

// Preserve the numeric order of finite binary32 coordinates, merging ±0.
constexpr unsigned orderKey(float x) noexcept {
    const auto bits = std::bit_cast<unsigned>(x);
    return bits & 0x80000000u ? 0u - bits : bits ^ 0x80000000u;
}

// Non-negative binary32 values sort by their unsigned representation.
// Validate authored settings without a soft-float call per comparison on
// fixed hardware. Negative zero is allowed only for inclusive bounds.
constexpr bool nonnegative(float value) {
#if ALPHA_PS1
    const unsigned bits = std::bit_cast<unsigned>(value);
    return bits < 0x7f800000u || bits == 0x80000000u;
#else
    return value >= 0 && std::isfinite(value);
#endif
}
constexpr bool positive(float value) {
#if ALPHA_PS1
    return std::bit_cast<unsigned>(value) - 1 < 0x7f7fffffu;
#else
    return value > 0 && std::isfinite(value);
#endif
}

// Checking settings individually for overflow is much cheaper than
// adding them on a processor without an FPU. Keep exact range checks
// for exceptional magnitudes, including sums that overflow.
template<class... Scalars>
constexpr bool finiteSum(Scalars... values) {
#if ALPHA_PS1
    static_assert(sizeof...(values) <= 8);
    if ((((std::bit_cast<unsigned>(values) & 0x7fffffffu) < std::bit_cast<unsigned>(0x1p124f)) && ...)) return true;
#endif
    return std::isfinite((... + values));
}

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

// The render table is quantized to 12 bits, but root motion is integrated
// into gameplay coordinates. Compute the original binary32 sin/cos pair
// with a bounded integer approximation and defer uncertain values to libm.
struct Rotation { float sine, cosine; };
namespace internal {
struct RotationSample { long long sine, cosine; };
inline constexpr auto rotationTable = [] {
    std::array<RotationSample, 65> samples{};
    // sin and cos of 1/16 radian. Recurrence error over 64 steps is
    // well below a single Q45 unit.
    constexpr double step = .06245931784238020, cstep = .9980475107000991;
    double s = 0, c = 1;
    for (auto& value : samples) {
        value = {static_cast<long long>(s * 0x1p45), static_cast<long long>(c * 0x1p45)};
        const auto next = s * cstep + c * step;
        c = c * cstep - s * step;
        s = next;
    }
    return samples;
}();

// Split Q45 values at bit 22. The omitted low-low term is < 0.5
// units. Including truncation the product error is below 1.5 units.
inline long long product(long long x, long long y) {
    constexpr int mask = (1 << 22) - 1;
    const int a = int(x >> 22), b = int(y >> 22);
    const auto cross = a * (y & mask) + b * (x & mask);
    return (static_cast<long long>(a) * b + (cross >> 22)) >> 1;
}

inline bool rounded(long long value, float& out, unsigned error = 16) {
    const auto magnitude = static_cast<unsigned long long>(value < 0 ? -value : value);
    // Refuse results very close to zero and all intervals which touch a
    // halfway point. Otherwise the whole interval rounds to the same float.
    if (magnitude < (1ull << 29)) return false;
    const unsigned top = highestBit(unsigned(magnitude >> 29)) + 29;
    const unsigned shift = top - 23, half = 1u << (shift - 1);
    const unsigned fraction = unsigned(magnitude) & ((half << 1) - 1);
    if (fraction >= half - error && fraction <= half + error) return false;
    const auto bits = ((top + 126u - 45) << 23) + unsigned((magnitude + half) >> shift);
    out = std::bit_cast<float>(bits | (value < 0 ? 0x80000000u : 0u));
    return true;
}
}
inline Rotation rotation(float radians) {
    const unsigned bits = std::bit_cast<unsigned>(radians);
    const unsigned absolute = bits & 0x7fffffffu;
    if (!absolute) return {radians, 1};
    // Rounded binary32 quarter-turns have small, nonzero residuals.
    if (absolute == std::bit_cast<unsigned>(0x1.921fb6p+0f))
        return {bits >> 31 ? -1.f : 1.f, -4.37113883e-8f};
    if (absolute == std::bit_cast<unsigned>(0x1.921fb6p+1f))
        return {bits >> 31 ? 8.74227766e-8f : -8.74227766e-8f, -1.f};
    // A binary32 angle in this interval converts to Q35 exactly.
    if (absolute >= std::bit_cast<unsigned>(0x1p-12f) && absolute <= std::bit_cast<unsigned>(4.f)) {
        const auto phase = static_cast<long long>((absolute & 0x7fffffu) | 0x800000u) << ((absolute >> 23) - 115);
        const unsigned index = unsigned((phase + (1ll << 30)) >> 31);
        const auto [s, c] = internal::rotationTable[index];
        // |r| <= 1/32. The Q35 residual is exact. Keep Q45 for the
        // addition to the table value: near a quadrant boundary the two
        // terms almost cancel. Retaining only Q35 often falls back to libm.
        const int r = int(phase - (static_cast<long long>(index) << 31));
        const auto square = static_cast<long long>(r) * r;
        const int q = int(square >> 30); // r^2 in Q40, at most 2^30
        const int cube = int((static_cast<long long>(q) * r) >> 30);
        const int fourth = int((static_cast<long long>(q) * q) >> 35);
        const int fifth = int((static_cast<long long>(fourth) * r) >> 35);
        const int sixth = int((static_cast<long long>(fourth) * q) >> 40);
        const auto ds = static_cast<long long>(r) * 1024 - cube / 6 + fifth / 120;
        const auto dc = -(square >> 26) + fourth / 24 - sixth / 720;
        Rotation pair;
        if (internal::rounded(s + internal::product(c, ds) + internal::product(s, dc), pair.sine) &&
            internal::rounded(c - internal::product(s, ds) + internal::product(c, dc), pair.cosine)) {
            if (bits >> 31) pair.sine = -pair.sine;
            return pair;
        }
    }
    return {float(std::sin(double(radians))), float(std::cos(double(radians)))};
}

namespace internal {
// atan(r) near k/32. The angle and the first derivative reduce the
// remaining angle to atan(v / (1 + kv/32)), with |v| <= 1/64.
struct HeadingSample {
    long long angle;
    long long slope;
};
inline constexpr auto headingTable = [] {
    std::array<HeadingSample, 33> table{};
    for (unsigned k = 0; k < table.size(); ++k) {
        const double t = k / 32.;
        // Use the pi/4 identity for the upper half so the alternating
        // series has ratio <= 1/4. The final error is below 2^-48.
        const double z = k <= 16 ? t : (t-1)/(1+t);
        double a = k <= 16 ? 0. : 0.7853981633974483;
        double p = z;
        for (int i = 1; i < 51; i += 2) {
            a += p/i;
            p *= -z*z;
        }
        table[k] = {static_cast<long long>(a * 0x1p45 + .5), static_cast<long long>(0x1p45 / (1+t*t) + .5)};
    }
    return table;
}();

// Binary32 mantissas leave eight bits for each native 32-bit division.
inline long long ratioQ45(unsigned small, unsigned big) {
    const auto shift = (big >> 23) - (small >> 23);
    if (shift > 45) return 0;
    const unsigned denominator = (big & 0x7fffffu) | 0x800000u;
    unsigned rest = (small & 0x7fffffu) | 0x800000u;
    unsigned long long q{};
    for (unsigned i = 0; i < 6; ++i) {
        rest <<= 8;
        q = (q << 8) | (rest / denominator);
        rest %= denominator;
    }
    return q >> (shift + 3);
}

inline long long acuteQ45(long long ratio) {
    const unsigned k = unsigned((ratio + (1ll << 39)) >> 40);
    const auto& sample = headingTable[k];
    const auto delta = ratio - (static_cast<long long>(k) << 40);
    const auto v = product(delta, sample.slope);
    const auto u = (v * k) >> 5;
    // |u| < 1/128. The remaining geometric tail after v*u^5
    // contributes less than one Q45 unit.
    const auto v1 = product(v, u), v2 = product(v1, u), v3 = product(v2, u);
    const auto v4 = product(v3, u), v5 = product(v4, u);
    const auto w = v - v1 + v2 - v3 + v4 - v5;
    // |w| <= 1/64, so both divisions fit native 32-bit operands.
    const auto square = product(w, w);
    const int cube = int(product(square, w)), fifth = int(product(cube, square));
    return sample.angle + w - cube / 3 + fifth / 5;
}
}

inline float heading(float y, float x) {
    const auto precise = [&] { return float(std::atan2(double(y), double(x))); };
    constexpr long long halfPi = static_cast<long long>(1.5707963267948966 * 0x1p45 + .5);
    const unsigned a = std::bit_cast<unsigned>(x), b = std::bit_cast<unsigned>(y);
    const unsigned ax = a & 0x7fffffffu, ay = b & 0x7fffffffu;
    const unsigned big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    if (!small && big <= 0x7f800000u) {
        if (!ay && !(a >> 31)) return y;
        const float angle = ay ? 0x1.921fb6p+0f : 0x1.921fb6p+1f;
        return b >> 31 ? -angle : angle;
    }
    if (small < 0x800000u || big >= 0x7f800000u) return precise();
    auto angle = internal::acuteQ45(internal::ratioQ45(small, big));
    if (ax < ay) angle = halfPi - angle;
    if (a >> 31) angle = 2 * halfPi - angle;
    float result;
    // Budget 32 units for division, table rounding, the nine products,
    // series remainders and conversion back to the original quadrant.
    if (!internal::rounded(angle, result, 32)) return precise();
    return b >> 31 ? -result : result;
}

}
