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
