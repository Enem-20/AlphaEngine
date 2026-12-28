#pragma once

#include <Alpha/Engine/PhysicsComponents.hpp>
#include <Alpha/Engine/PhysicsQueries.hpp>

namespace Alpha::Engine::Physics {

namespace joint {
using namespace query;
template<class Body> Vec3 velocity(const Body& body, float units) {
    if (body.fixed) return {};
    if constexpr (requires { body.vz; })
        return {body.vx, body.vy, body.vz};
    else
        return {body.vx * units, body.vy * units, 0};
}
template<class Body> void velocity(Body& body, Vec3 v, float units) {
    if (body.fixed) return;
    body.vx = v.x / units;
    body.vy = v.y / units;
    if constexpr (requires { body.vz; }) body.vz = v.z;
}
inline Vec3 axis(unsigned index) {
    return {float(index == 0), float(index == 1), float(index == 2)};
}
inline Vec3 tangent(unsigned index, Vec3 v) {
    return index == 0 ? Vec3{0, -v.z, v.y} : index == 1 ? Vec3{v.z, 0, -v.x} : Vec3{-v.y, v.x, 0};
}
inline Vec3 compose(const Levels::Basis& parent, const Levels::Basis& local) {
    auto b = local;
    b.right = parent.world(local.right);
    b.up = parent.world(local.up);
    b.back = parent.world(local.back);
    return b.angles();
}

// Relative rotation about a single target-frame axis. The off-centre anchor
// turns linear acceleration (including gravity) into pendulum motion.
template<unsigned D>
Vec3 hinge(const Joint<D>& j, Transform& object, const Levels::Basis& parent, Vec3 anchor, Vec3 target, Vec3 speed,
           float dt) {
    using Basis = Levels::Basis;
    const unsigned index = D == 2 ? 2u : unsigned(j.axis);
    const auto direction = axis(index);
    const auto projected = [&](Vec3 v) { return sub(v, mul(direction, dot(direction, v))); };
    Vec3 reference = projected(mul(anchor, -1));
    auto position = projected(parent.local(sub(object.position, target)));
    if (dot(reference, reference) < 1.e-10f || dot(position, position) < 1.e-10f || j.motorSpeed != 0) {
        reference = axis((index + 1) % 3);
        position = parent.local(Basis(object.rotation).world(reference));
    }
    float angle = std::atan2(dot(tangent(index, reference), position), dot(reference, position)) / Basis::rad;
    if (j.motorSpeed != 0) {
        angle += j.motorSpeed * dt;
        if (j.minimum == -180 && j.maximum == 180) {
            angle = std::fmod(angle, 360.f);
            if (angle > 180) angle -= 360;
            if (angle < -180) angle += 360;
        }
    }
    angle = std::clamp(angle, j.minimum, j.maximum);
    const Basis local(mul(direction, angle));
    object.rotation = compose(parent, local);
    const auto arm = parent.world(tangent(index, local.world(mul(anchor, -1))));
    const float r2 = dot(arm, arm);
    if (r2 < 1.e-10f) return {};
    float omega = j.motorSpeed == 0 ? dot(speed, arm) / r2 : j.motorSpeed * Basis::rad;
    if ((angle <= j.minimum && omega < 0) || (angle >= j.maximum && omega > 0)) omega = 0;
    return mul(arm, omega);
}
} // namespace joint

// Joint distances and offsets are scene units. A null partner is a fixed world
// reference. Non-body targets are kinematic frames, e.g. a moving platform.
template<unsigned D, class Body>
bool solveJoint(const Joint<D>& j, Transform& pose, Body& body, float dt, Transform* partner = nullptr,
                Body* linked = nullptr, float units = 1) {
    using namespace joint;
    if (!j.valid() || !(dt > 0 && units > 0) || !std::isfinite(dt) || !std::isfinite(units) || partner == &pose ||
        linked == &body || (linked && !partner))
        return false;
    if constexpr (D == 3) units = 1;
    if (body.fixed) return true;
    const float wa = 1 / std::max(.001f, body.density);
    const float wb = linked && !linked->fixed ? 1 / std::max(.001f, linked->density) : 0.f;
    const float weight = wa + wb;
    auto orientation = partner ? partner->rotation : Vec3{};
    if constexpr (D == 2) orientation = {0, 0, orientation.z};
    const Levels::Basis frame(orientation);
    const auto anchor = Vec3{j.anchorX, j.anchorY, D == 2 ? 0.f : j.anchorZ};
    auto target = frame.shift(partner ? partner->position : Vec3{}, j.targetX, j.targetY, D == 2 ? 0.f : j.targetZ);
    if constexpr (D == 2) target.z = pose.position.z;
    const auto a = velocity(body, units), b = linked ? velocity(*linked, units) : Vec3{};
    const auto relative = sub(a, b);
    Vec3 shift{}, change{};
    if (j.kind == j.Hinge || j.kind == j.Fixed) {
        Vec3 desired{};
        if (j.kind == j.Fixed)
            pose.rotation = orientation;
        else
            desired = hinge(j, pose, frame, anchor, target, relative, dt);
        shift = sub(target, add(pose.position, Levels::Basis(pose.rotation).world(anchor)));
        change = sub(desired, relative);
    } else {
        auto delta = sub(add(pose.position, Levels::Basis(pose.rotation).world(anchor)), target);
        if constexpr (D == 2) delta.z = 0;
        const float distance = query::length(delta);
        const Vec3 n = distance > 1.e-7f ? mul(delta, 1 / distance) : Vec3{1, 0, 0};
        const float speed = dot(relative, n), stretch = distance - j.length;
        if (j.kind == j.Spring) {
            // Implicit damping and stiffness prevent a stiff spring from
            // injecting energy at coarse fixed-step rates.
            const auto k = j.damping + j.stiffness * dt;
            const float impulse = -dt * (stretch * j.stiffness + k * speed) / (1 + dt * k * weight);
            change = mul(n, impulse * weight);
            shift = mul(change, dt);
        } else {
            shift = mul(n, -stretch);
            change = mul(n, -speed);
        }
    }
    if (!finite(change) || !finite(shift) || !finite(pose.rotation)) return false;
    pose.position = add(pose.position, mul(shift, wa / weight));
    velocity(body, add(a, mul(change, wa / weight)), units);
    if (wb > 0) {
        partner->position = sub(partner->position, mul(shift, wb / weight));
        velocity(*linked, sub(b, mul(change, wb / weight)), units);
    }
    return true;
}
} // namespace Alpha::Engine::Physics
