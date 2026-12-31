#pragma once

#include <Alpha/Engine/Physics.hpp>
#include <Alpha/Engine/detail/PhysicsWide.hpp>

namespace Alpha::Engine::MegaDrive {
template<unsigned D> struct Joint {
    static_assert(D == 2 || D == 3);
    enum Kind : unsigned char { Distance, Pin, Spring };
    Kind kind{Distance};
    Fixed anchor[D]{}, target[D]{};
    Fixed length{Fixed(1)}, stiffness{Fixed(.25f)}, damping{Fixed(.25f)};
};

using Joint2D = Joint<2>;
using Joint3D = Joint<3>;

// Anchor offsets are relative to each body. With no partner, target is a
// world point. Either body can be immovable. Stage both corrections first.
template<unsigned D>
[[nodiscard]] bool solveJoint(const Joint<D>& joint, Physics::PortableBody<D, Fixed>& body,
                              Fixed dt = Fixed(1), Physics::PortableBody<D, Fixed>* partner = nullptr) {
    using namespace physics_detail;
    const int a = body.inverseMass.raw(), b = partner ? partner->inverseMass.raw() : 0;
    if (&body == partner || a < 0 || b < 0 || a + b == 0 || dt.raw() <= 0 ||
        joint.kind > Joint<D>::Spring || joint.length.raw() < 0 || joint.stiffness.raw() < 0 ||
        joint.damping.raw() < 0 || (joint.kind == Joint<D>::Spring && dt.raw() > Fixed::one))
        return false;
    int delta[D], speed[D];
    Wide squared = 0, dot = 0;
    for (unsigned i = 0; i < D; ++i) {
        delta[i] = body.position[i].raw() + joint.anchor[i].raw() - joint.target[i].raw()
                 - (partner ? partner->position[i].raw() : 0);
        speed[i] = body.velocity[i].raw() - (partner ? partner->velocity[i].raw() : 0);
        squared += Wide(delta[i]) * delta[i];
        dot += Wide(speed[i]) * delta[i];
    }
    // Ten guard bits keep projections stable even for subpixel anchors.
    constexpr int scale = 1024;
    const auto distance = root(Natural(squared) * scale * scale);
    if (!squared) { // A reproducible axis when the anchors coincide.
        delta[0] = 1;
        squared = 1;
        dot = speed[0];
    }
    const int divisor = distance ? int(distance) : scale;
    int impulse = 0;
    if (joint.kind == Joint<D>::Spring) {
        // Implicit spring and damper. For dt <= one tick all products,
        // including the scaled denominator, are bounded by signed 64 bits.
        constexpr int unit = Fixed::one;
        const int stretch = nearest(distance, scale) - joint.length.raw();
        const int radial = nearest(dot * scale, divisor);
        const Wide k = joint.stiffness.raw();
        const Wide drag = joint.damping.raw() * unit + k * dt.raw();
        const Wide weight = (a + b) * dt.raw();
        impulse = nearest(-weight * (k * unit * stretch + drag * radial),
                          Wide(unit) * unit * unit * unit + weight * drag);
    }
    Fixed posA[D], velA[D], posB[D], velB[D];
    auto split = [&](int shift, int x, int y, Fixed& left, Fixed& right) {
        const auto part = nearest(Wide(shift) * a, a + b);
        x += part;
        y -= shift - part;
        if (x < -32767 || x > 32767 || y < -32767 || y > 32767) return false;
        left = Fixed::fromRaw(x);
        right = Fixed::fromRaw(y);
        return true;
    };
    for (unsigned i = 0; i < D; ++i) {
        int dx{}, dv{};
        const int separation = distance ? delta[i] : 0;
        if (joint.kind == Joint<D>::Pin) {
            dx = -separation;
            dv = -speed[i];
        } else if (joint.kind == Joint<D>::Distance) {
            dx = nearest(Wide(delta[i]) * scale * joint.length.raw(), divisor) - separation;
            dv = nearest(-dot * delta[i], squared);
        } else {
            dv = nearest(Wide(delta[i]) * scale * impulse, divisor);
            dx = nearest(Wide(dv) * dt.raw(), Fixed::one);
        }
        if (!split(dx, body.position[i].raw(), partner ? partner->position[i].raw() : 0, posA[i], posB[i]) ||
            !split(dv, body.velocity[i].raw(), partner ? partner->velocity[i].raw() : 0, velA[i], velB[i]))
            return false;
    }
    for (unsigned i = 0; i < D; ++i) {
        body.position[i] = posA[i];
        body.velocity[i] = velA[i];
        if (partner) {
            partner->position[i] = posB[i];
            partner->velocity[i] = velB[i];
        }
    }
    return true;
}
}
