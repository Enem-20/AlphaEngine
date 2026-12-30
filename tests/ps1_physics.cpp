#include <Alpha/Engine/PortablePhysics.hpp>

namespace Alpha::Engine::Physics {
template class PortableWorld<2, 8, Fixed16>;
template class PortableWorld<3, 8, Fixed16>;
static_assert(sizeof(PortableWorld<2, 128, Fixed16>) + sizeof(PortableWorld<3, 128, Fixed16>) < 24 * 1024);
}

template<class T> constexpr bool finiteNumbers() {
    using Limits = std::numeric_limits<T>;
    return std::isfinite(T{}) && std::isfinite(-T{}) && std::isfinite(Limits::min()) &&
           std::isfinite(Limits::denorm_min()) && std::isfinite(-Limits::denorm_min()) &&
           std::isfinite(Limits::max()) && std::isfinite(Limits::lowest()) &&
           !std::isfinite(Limits::quiet_NaN()) && !std::isfinite(Limits::signaling_NaN()) &&
           !std::isfinite(Limits::infinity()) && !std::isfinite(-Limits::infinity());
}
static_assert(finiteNumbers<float>() && finiteNumbers<double>());
static_assert(std::sqrt(1.f) == 1.f && std::sqrt(2.f) == 0x1.6a09e6p0f && std::sqrt(.25f) == .5f);
static_assert(std::sqrt(std::numeric_limits<float>::min()) == 0x1p-63f);
static_assert(std::sqrt(std::numeric_limits<float>::max()) == 0x1.fffffep63f);

// Exact nearest-root criterion for both exponent parities, including the
// top of a binade where the 16-bit Newton estimate rounds up to 65536.
constexpr bool checkSquareRoots() {
    for (unsigned parity : {0u, 1u}) {
        for (unsigned i = 0; i < 512; ++i) {
            const unsigned mantissa = 0xffffffu - (i * 0x4000u);
            const float value = std::bit_cast<float>(mantissa + ((126u + parity) << 23));
            const auto bits = std::bit_cast<unsigned>(std::sqrt(value));
            const long long root = bits - (126u << 23);
            const long long radicand = static_cast<long long>(mantissa) << (23 + parity);
            const auto residual = radicand - root * root;
            if (residual <= -root || residual > root) return false;
        }
    }
    return true;
}
static_assert(checkSquareRoots());
static_assert(Alpha::Engine::FixedMath::nonnegative(-0.f) && !Alpha::Engine::FixedMath::positive(-0.f));
static_assert(Alpha::Engine::FixedMath::positive(std::numeric_limits<float>::denorm_min()));
static_assert(!Alpha::Engine::FixedMath::positive(std::numeric_limits<float>::infinity()));
static_assert(!Alpha::Engine::FixedMath::nonnegative(std::numeric_limits<float>::quiet_NaN()));
