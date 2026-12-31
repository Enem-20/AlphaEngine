#pragma once

#if defined(ALPHA_MEGADRIVE) && ALPHA_MEGADRIVE
#include <Alpha/Engine/PhysicsFixed.hpp>
#else
#include <Alpha/Engine/FixedMath.hpp>
#include <cmath>
#endif

namespace Alpha::Engine::Physics {
#if defined(ALPHA_MEGADRIVE) && ALPHA_MEGADRIVE
using PortableFixed = MegaDrive::Fixed;
using PortableScalar = PortableFixed;
#else
using PortableScalar = float;
class Fixed16 {
    int raw_{};
    static constexpr int one = 65536;
    static constexpr Fixed16 bounded(long long value) {
        Fixed16 result;
        result.raw_ = value > 2147483647 ? 2147483647 : value < -2147483647 ? -2147483647 : int(value);
        return result;
    }

  public:
    constexpr Fixed16() = default;
    constexpr explicit Fixed16(int n) noexcept : raw_(bounded(static_cast<long long>(n) * one).raw_) {}
    constexpr explicit Fixed16(float n) noexcept : raw_(FixedMath::fromFloat<16>(n)) {}
    constexpr explicit operator float() const { return FixedMath::toFloat<16>(raw_); }
    constexpr int raw() const { return raw_; }
    constexpr bool operator==(Fixed16 b) const { return raw_ == b.raw_; }
    constexpr bool operator<(Fixed16 b) const { return raw_ < b.raw_; }
    constexpr bool operator>(Fixed16 b) const { return raw_ > b.raw_; }
    constexpr Fixed16 operator-() const { return bounded(-raw_); }
    constexpr Fixed16 operator+(Fixed16 b) const { return bounded(static_cast<long long>(raw_) + b.raw_); }
    constexpr Fixed16 operator-(Fixed16 b) const { return bounded(static_cast<long long>(raw_) - b.raw_); }
    constexpr Fixed16 operator*(Fixed16 b) const {
        return bounded(static_cast<long long>(raw_) * b.raw_ / one);
    }
    constexpr Fixed16 operator/(Fixed16 b) const {
        return b.raw_ ? bounded(static_cast<long long>(raw_) * one / b.raw_) : Fixed16{};
    }
    friend constexpr Fixed16 squareRoot(Fixed16 n) {
        if (n.raw_ < 1)
            return {};
        unsigned long long rest = static_cast<unsigned>(n.raw_);
        rest <<= 16;
        unsigned long long root = 0;
        for (unsigned long long bit = 1ull << 46; bit; bit >>= 2) {
            if (rest >= root + bit) {
                rest -= root + bit;
                root = (root >> 1) + bit;
            } else {
                root >>= 1;
            }
        }
        return bounded(root);
    }
};
using PortableFixed = Fixed16;
inline float squareRoot(float n) {
    return std::sqrt(n);
}
inline double squareRoot(double n) {
    return std::sqrt(n);
}
#endif

template <class S>
concept PhysicsScalar = requires(S a, S b) {
    S(1);
    S(.5f);
    S(a + b);
    S(a - b);
    S(-a);
    S(a * b);
    S(a / b);
    bool(a < b);
    bool(a > b);
    bool(a == b);
    S(squareRoot(a));
};
}
