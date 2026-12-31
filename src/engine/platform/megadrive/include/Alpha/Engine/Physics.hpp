#pragma once

#include <Alpha/Engine/PortablePhysics.hpp>

namespace Alpha::Engine::MegaDrive {
using Body2D = Physics::PortableBody<2, Fixed>;
using Body3D = Physics::PortableBody<3, Fixed>;
using Contact2D = Physics::PortableContact<2, Fixed>;
using Contact3D = Physics::PortableContact<3, Fixed>;
template <unsigned Capacity> using Physics2D = Physics::PortableWorld<2, Capacity, Fixed>;
template <unsigned Capacity> using Physics3D = Physics::PortableWorld<3, Capacity, Fixed>;

// Bounds refer to the body's origin. Only reflect outward motion, so a body
// spawning outside the viewport can re-enter without losing its velocity.
inline bool constrain(Body2D& body, int minX, int maxX, int minY, int maxY) noexcept {
    auto clip = [&](unsigned axis, Fixed lo, Fixed hi) {
        auto& p = body.position[axis];
        auto& v = body.velocity[axis];
        const bool below = p < lo;
        if (!below && !(p > hi)) return false;
        p = below ? lo : hi;
        if (below ? v < Fixed{} : v > Fixed{}) {
            using namespace Physics::contact;
            v = -v * minOf(Fixed(1), maxOf(Fixed{}, body.restitution));
        }
        return true;
    };
    const bool x = clip(0, Fixed(minX), Fixed(maxX));
    const bool y = clip(1, Fixed(minY), Fixed(maxY));
    return x || y;
}
}
