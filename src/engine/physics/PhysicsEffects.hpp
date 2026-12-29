#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/PhysicsJoints.hpp>

namespace Alpha::Engine::Physics {

struct VehicleInput {
    float throttle{}, steering{}, brake{};
};

struct VehicleWheel3D {
    Vec3 mount{};
    float radius{.3f}, travel{.4f};
    bool steering{}, driven{true};

    // Output of the last fixed step. Lengths are in scene units and angles
    // in degrees. Keep this state with the vehicle, including between frames.
    float compression{}, turn{}, spin{};
    bool grounded{};

    void place(const Transform& chassis, Transform& wheel) const {
        const Levels::Basis frame(chassis.rotation);
        wheel.position = frame.shift(chassis.position, mount.x, mount.y - travel + compression, mount.z);
        wheel.rotation = joint::compose(frame, Levels::Basis({spin, turn, 0}));
    }
};

// Suspension and tyre impulses per unit chassis mass. The normal rigid body
// step still owns gravity, contact with obstacles and position integration.
struct Vehicle3D {
    float acceleration{8}, braking{15}, maxSteering{32}, grip{1.2f};
    float spring{140}, damping{18};
    float yawRate{}; // radians per second about the chassis up axis

    template<bool Indexed>
    bool drive(const PhysicsQueries<3, Indexed>& road, Transform& chassis, RigidBody3D& body,
               std::span<VehicleWheel3D> wheels, VehicleInput input, float dt, QueryFilter filter = {}) {
        using namespace query;
        using Levels::Basis;
        const auto velocity = joint::velocity(body, 1);
        if (body.fixed || wheels.empty() || !(dt > 0 && dt <= 1) ||
            !(acceleration >= 0 && braking >= 0 && maxSteering >= 0 && maxSteering < 90 &&
              grip >= 0 && spring >= 0 && damping >= 0) ||
            !std::isfinite(acceleration + braking + grip + spring + damping) || !std::isfinite(yawRate) ||
            !finite(chassis.position) || !finite(chassis.rotation) || !finite(velocity) ||
            !finite({input.throttle, input.steering, input.brake})) return false;
        // Approximate the yaw inertia by equal masses at the wheel mounts.
        float inertia{};
        for (const auto& wheel : wheels) {
            if (!finite(wheel.mount) || !(wheel.radius > 0 && wheel.travel > 0) ||
                !std::isfinite(wheel.radius + wheel.travel) || !std::isfinite(wheel.spin)) return false;
            inertia += wheel.mount.x * wheel.mount.x + wheel.mount.z * wheel.mount.z;
        }
        if (!std::isfinite(inertia)) return false;
        const Basis frame(chassis.rotation);
        const float steer = -std::clamp(input.steering, -1.f, 1.f) * maxSteering;
        const float motor = std::clamp(input.throttle, -1.f, 1.f) * acceleration * dt;
        const float brake = std::clamp(input.brake, 0.f, 1.f) * braking * dt;
        Vec3 change{};
        float torque{};
        for (auto& wheel : wheels) {
            wheel.turn = wheel.steering ? steer : 0;
            wheel.compression = 0;
            const Vec3 mount = add(chassis.position, frame.world(wheel.mount));
            const auto hit = road.sphereCast(mount, mul(frame.up, -wheel.travel), wheel.radius, filter);
            wheel.grounded = hit && dot(hit.normal, frame.up) > .1f;
            if (!wheel.grounded) continue;
            wheel.compression = std::clamp(wheel.travel - hit.distance + hit.penetration, 0.f, wheel.travel);
            // Velocity of the contact patch includes the current yaw rate.
            const auto tangent = frame.world(joint::tangent(1, wheel.mount));
            const auto speed = add(velocity, mul(tangent, yawRate));
            const auto normal = hit.normal;
            const float support = std::max(0.f, spring * wheel.compression - damping * dot(speed, normal))
                                  * dt / (1 + dt * (damping + spring * dt));
            change = add(change, mul(normal, support));
            const float angle = wheel.turn * Basis::rad;
            auto forward = frame.world({-std::sin(angle), 0, -std::cos(angle)});
            forward = sub(forward, mul(normal, dot(forward, normal)));
            forward = mul(forward, 1 / length(forward));
            const Vec3 across{forward.y * normal.z - forward.z * normal.y,
                              forward.z * normal.x - forward.x * normal.z,
                              forward.x * normal.y - forward.y * normal.x};
            const float along = dot(speed, forward);
            const float driven = along + (wheel.driven ? motor : 0);
            const float target = driven - std::clamp(driven, -brake, brake);
            auto tyre = sub(mul(forward, target - along), mul(across, dot(speed, across)));
            const float demand = length(tyre);
            // Longitudinal and lateral traction share one friction circle.
            if (demand > grip * support) tyre = mul(tyre, grip * support / demand);
            change = add(change, tyre);
            torque += dot(tangent, tyre);
            wheel.spin = std::fmod(wheel.spin - along * dt / (wheel.radius * Basis::rad), 360.f);
        }
        joint::velocity(body, add(velocity, mul(change, 1.f / float(wheels.size()))), 1);
        if (inertia > 1.e-6f) yawRate += torque / inertia;
        if (yawRate) chassis.rotation = joint::compose(frame, Basis({0, yawRate * dt / Basis::rad, 0}));
        return true;
    }
};

// A transient view of a parent-first chain or branching skeleton. A part's
// parent is a local index, independent of scene slot numbers and runtime IDs.
struct RagdollPart3D {
    Transform* pose{};
    RigidBody3D* body{};
    int parent{-1};
    Joint3D joint{.kind = Joint3D::Hinge};
};

struct Ragdoll3D {
    unsigned iterations{4};

    static bool valid(std::span<const RagdollPart3D> parts) {
        using namespace query;
        for (unsigned i = 0; i < parts.size(); ++i) {
            const auto& part = parts[i];
            if (!part.pose || !part.body || !finite(part.pose->position) || !finite(part.pose->rotation) ||
                !finite(joint::velocity(*part.body, 1)) || !(part.body->density > 0) ||
                !std::isfinite(part.body->density)) return false;
            if (!i) {
                if (part.parent != -1) return false;
                continue;
            }
            const auto& j = part.joint;
            if (part.parent < 0 || unsigned(part.parent) >= i || !j.valid() || j.motorSpeed ||
                (j.kind != Joint3D::Hinge && j.kind != Joint3D::Fixed)) return false;
            for (unsigned k = 0; k < i; ++k)
                if (parts[k].pose == part.pose || parts[k].body == part.body) return false;
        }
        return parts.size() >= 2;
    }

    // Transfer the animated character's linear velocity to every limb and
    // apply the additional velocity only at the point of impact.
    static bool release(std::span<const RagdollPart3D> parts, Vec3 velocity = {}, unsigned hit = 0, Vec3 kick = {}) {
        if (hit >= parts.size() || !valid(parts) || !query::finite(velocity) ||
            !query::finite(query::add(velocity, kick))) return false;
        for (unsigned i = 0; i < parts.size(); ++i) {
            auto& body = *parts[i].body;
            body.fixed = false;
            joint::velocity(body, i == hit ? query::add(velocity, kick) : velocity, 1);
        }
        return true;
    }

    // Run after rigid body contacts. Alternating the order lets an impact
    // travel back through the skeleton as well as out towards the limbs.
    bool solve(std::span<const RagdollPart3D> parts, float dt) const {
        if (!iterations || iterations > 32 || !(dt > 0 && dt <= 1) || !valid(parts)) return false;
        for (unsigned pass = 0; pass < iterations; ++pass) {
            for (unsigned i = 1; i < parts.size(); ++i) {
                const auto& child = parts[pass % 2 ? parts.size() - i : i];
                const auto& parent = parts[child.parent];
                if (!solveJoint(child.joint, *child.pose, *child.body, dt, parent.pose, parent.body)) return false;
            }
        }
        return true;
    }
};

// The caller supplies inactive pieces with local offsets and rotations.
// Reuse their existing bodies so a fracture never needs a runtime allocation.
struct Destructible3D {
    float integrity{100}, scatter{3};

    bool broken() const { return integrity == 0; }

    template<class Object>
    Result<bool> impact(Object& intact, std::span<std::type_identity_t<Object>* const> pieces,
                        float damage, Vec3 point, Vec3 impulse = {}) {
        using namespace query;
        if (broken()) return false;
        if (!intact.active() || !(damage >= 0 && integrity > 0 && scatter >= 0) ||
            !std::isfinite(damage + integrity + scatter) || !finite(point) || !finite(impulse))
            return fail("Invalid fracture impact");
        if (damage < integrity) {
            integrity -= damage;
            return false;
        }
        const auto& source = intact.transform();
        if (pieces.empty() || !finite(source.position) || !finite(source.rotation))
            return fail("Invalid fracture source");
        const Levels::Basis frame(source.rotation);
        auto radial = [&](Vec3 position) {
            auto delta = sub(position, point);
            const float distance = length(delta);
            return distance > 1.e-6f ? mul(delta, scatter / distance) : Vec3{};
        };
        // Validate the full set before changing any object. Weight the
        // separation velocities so their net linear impulse is zero.
        float mass{};
        Vec3 average{};
        for (unsigned i = 0; i < pieces.size(); ++i) {
            auto* piece = pieces[i];
            if (!piece || piece->active()) return fail("Expected inactive fracture piece");
            for (unsigned j = 0; j < i; ++j)
                if (piece == pieces[j]) return fail("Duplicate fracture piece");
            auto* body = piece->template getComponent<RigidBody3D>();
            const auto& pose = piece->transform();
            if (!body || !(body->density > 0) || !finite(pose.position) || !finite(pose.rotation))
                return fail("Invalid fracture piece");
            const Vec3 size = ColliderSize::forObject(*piece, pose.scale);
            const float weight = body->density * std::abs(size.x * size.y * size.z);
            if (!(weight > 0 && std::isfinite(weight))) return fail("Invalid fragment mass");
            average = add(average, mul(radial(add(source.position, frame.world(pose.position))), weight));
            mass += weight;
        }
        const auto* original = intact.template getComponent<RigidBody3D>();
        const auto velocity = original ? joint::velocity(*original, 1) : Vec3{};
        const Vec3 drift = add(velocity, mul(sub(impulse, average), 1 / mass));
        if (!std::isfinite(mass) || !finite(drift)) return fail("Invalid fracture momentum");
        integrity = 0;
        intact.setActive(false);
        for (auto* piece : pieces) {
            auto& pose = piece->transform();
            pose.position = add(source.position, frame.world(pose.position));
            pose.rotation = joint::compose(frame, Levels::Basis(pose.rotation));
            auto& body = *piece->template getComponent<RigidBody3D>();
            body.fixed = false;
            joint::velocity(body, add(drift, radial(pose.position)), 1);
            piece->setActive(true);
        }
        return true;
    }
};
} // namespace Alpha::Engine::Physics
