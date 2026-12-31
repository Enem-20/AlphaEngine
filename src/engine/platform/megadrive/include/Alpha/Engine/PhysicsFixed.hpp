#pragma once

namespace Alpha::Engine::MegaDrive {
// Signed Q10.6. Symmetric saturation keeps abs() and unary minus exact.
// A 16-bit operand maps to MULS.W and the product fits a signed 32-bit int.
class Fixed {
    short value_{};
    static constexpr int limit = 32767;

  public:
    static constexpr auto type = "Alpha.MegaDrive.Fixed.Q10.6.v1";
    static constexpr int one = 64;
    constexpr Fixed() = default;
    constexpr explicit Fixed(int pixels) noexcept
        : value_(pixels >= 512 ? limit : pixels <= -512 ? -limit : pixels * one) {}
    // PortableBody defaults such as friction use float literals. Convert these
    // at compile time only so an accidental runtime float cannot pull in libm.
    consteval explicit Fixed(float n) noexcept
        : value_(n >= 512 ? limit : n <= -512 ? -limit : int(n * one)) {}
    static constexpr Fixed fromRaw(int value) noexcept {
        Fixed result;
        result.value_ = value > limit ? limit : value < -limit ? -limit : value;
        return result;
    }
    constexpr int raw() const noexcept { return value_; }
    constexpr int integer() const noexcept { return value_ / one; }
    // A save stores exactly one signed 16-bit value. Visit a temporary so a
    // malformed record cannot break the symmetric range used by arithmetic.
    static constexpr auto fields(auto& value, auto visit) {
        short raw = value.value_;
        auto result = visit(raw);
        if constexpr (requires { value.value_ = raw; bool(result); }) {
            if (!result || raw < -limit) return false;
            value.value_ = raw;
        }
        return result;
    }
    constexpr bool operator==(Fixed b) const noexcept { return value_ == b.value_; }
    constexpr bool operator<(Fixed b) const noexcept { return value_ < b.value_; }
    constexpr bool operator>(Fixed b) const noexcept { return value_ > b.value_; }
    constexpr Fixed operator-() const noexcept { return fromRaw(-value_); }
    constexpr Fixed operator+(Fixed b) const noexcept { return fromRaw(value_ + b.value_); }
    constexpr Fixed operator-(Fixed b) const noexcept { return fromRaw(value_ - b.value_); }
    constexpr Fixed operator*(Fixed b) const noexcept { return fromRaw(value_ * b.value_ / one); }
    constexpr Fixed operator/(Fixed b) const noexcept {
        if (!b.value_) return {};
        int scaled = value_ * one;
#if defined(__m68k__)
        if (!__builtin_is_constant_evaluated() && !__builtin_constant_p(b.value_)) {
            // One signed 32/16 division. DIVS leaves the quotient in the low
            // word and sets V on overflow, including a positive 32768 result.
            unsigned char overflow;
            asm("divs.w %2,%0\n\tsvs %1" : "+d"(scaled), "=d"(overflow) : "d"(b.value_) : "cc");
            if (overflow) return fromRaw((value_ < 0) != (b.value_ < 0) ? -limit : limit);
            return fromRaw(static_cast<short>(scaled));
        }
#endif
        return fromRaw(scaled / b.value_);
    }
    friend constexpr Fixed squareRoot(Fixed n) noexcept {
        if (n.value_ <= 0) return {};
        unsigned rest = unsigned(n.value_) * one;
        unsigned root = 0;
        for (unsigned bit = 1u << 20; bit; bit >>= 2) {
            if (rest >= root + bit) {
                rest -= root + bit;
                root = (root >> 1) + bit;
            } else {
                root >>= 1;
            }
        }
        return fromRaw(root);
    }
};
static_assert(sizeof(Fixed) == 2 && sizeof(int) == 4);
}
