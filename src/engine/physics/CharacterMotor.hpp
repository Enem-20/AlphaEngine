#pragma once
#include <Alpha/Engine/FixedMath.hpp>

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/CharacterController3D.hpp>
#include <utility>

namespace Alpha::Engine::Physics {

// Gameplay coordinates are at the feet. Only the low-level sweep uses
// capsule centres. Keep the jump integrator independent of measured velocity:
// climbing a step or riding a lift must never launch the character.
struct CharacterMotor {
    static constexpr auto type = "Alpha.CharacterMotor.v1";
    float speed{4}, gravity{9.81f}, jumpSpeed{5}, maxFallSpeed{55};
    unsigned obstacles{~0u};
    bool followPlatform{true};

    Vec3 desiredVelocity{}, rootMotion{};
    bool jumpRequested{}, hasRootMotion{};

    Vec3 velocity{}, groundNormal{};
    std::uint64_t ground{};
    float verticalSpeed{};
    bool initialized{}, grounded{}, hitWall{}, hitCeiling{}, stepped{}, blocked{};

    // Anchors are values, never borrowed scene pointers. A teleport invalidates
    // the old anchor without snapping the actor back to the platform.
    Vec3 platformLocal{}, platformFoot{};
    bool attached{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("speed", v.speed);
        visit("gravity", v.gravity);
        visit("jumpSpeed", v.jumpSpeed);
        visit("maxFallSpeed", v.maxFallSpeed);
        visit("obstacles", v.obstacles);
        visit("followPlatform", v.followPlatform);
    }

    bool valid() const {
        return FixedMath::nonnegative(speed) && FixedMath::nonnegative(gravity) &&
               FixedMath::nonnegative(jumpSpeed) && FixedMath::positive(maxFallSpeed) &&
               FixedMath::finiteSum(speed, gravity, jumpSpeed, maxFallSpeed) && std::isfinite(verticalSpeed) &&
               query::finite(desiredVelocity) && query::finite(rootMotion) && query::finite(velocity) &&
               query::finite(groundNormal) && query::finite(platformLocal) && query::finite(platformFoot);
    }

    void drive(float x, float z, bool jump = false) {
        Vec3 direction{x, 0, z};
        desiredVelocity = query::mul(direction, speed / std::max(1.f, query::length(direction)));
        jumpRequested |= jump;
    }

    // A sampled clip supplies this step's displacement instead of integrating
    // desiredVelocity again. The zero delta of a planted foot matters too.
    void addRootMotion(Vec3 worldDelta) {
        rootMotion = query::add(rootMotion, worldDelta);
        hasRootMotion = true;
    }

    struct NoPlatforms {
        const Transform* operator()(std::uint64_t) const { return nullptr; }
    };
    template<class Platform = NoPlatforms, class Contact = std::nullptr_t>
    [[nodiscard]] Status step(const auto& world, Vec3& feet, float dt, const CharacterController3D& shape = {},
                              std::uint64_t self = 0, Platform platform = {}, Contact&& contact = nullptr) {
        using namespace query;
        if (!(dt >= 0 && std::isfinite(dt)) || !valid() || !shape.valid() || !finite(feet))
            return fail("Invalid character motor, capsule or time step");
        if (!dt) return {};
        const QueryFilter filter{obstacles, self};
        Vec3 center = feet;
        center.y += shape.height * .5f;
        CharacterMotion3D ride{};
        const auto moved = sub(feet, platformFoot);
        if (followPlatform && attached && grounded && ground && dot(moved, moved) <= shape.skin * shape.skin) {
            if (const auto* pose = platform(ground)) {
                const auto r = pose->rotation;
                const auto local = r.x || r.y || r.z ? Levels::Basis(r).world(platformLocal) : platformLocal;
                const auto anchor = add(pose->position, local);
                const auto carry = sub(anchor, platformFoot);
                if (!finite(carry)) return fail("Invalid character platform transform");
                if (dot(carry, carry) > 1.e-12f) {
                    // Sweep the carrier leg separately. The platform has already
                    // moved and would otherwise push us up twice on a rising lift.
                    auto sweep = shape;
                    sweep.stepHeight = sweep.snapDistance = 0;
                    ride = sweep.moveOn(world, center, carry, {obstacles, ground});
                    center = ride.position;
                }
            }
        }

        float initial = verticalSpeed;
        if (jumpRequested && jumpSpeed > 0) {
            // Check present support even on the first tick, or after a lift
            // disappeared between input sampling and simulation.
            bool supported{};
            if (!initialized || grounded) {
                const auto support = shape.moveOn(world, center, {}, filter);
                supported = support.grounded;
                if (supported) center = support.position;
            }
            if constexpr (requires { contact.launch(supported); }) supported = contact.launch(supported);
            if (supported) initial = jumpSpeed;
        }
        const float next = std::max(-maxFallSpeed, initial - gravity * dt);
        Vec3 delta = hasRootMotion ? rootMotion : Vec3{desiredVelocity.x * dt, 0, desiredVelocity.z * dt};
        const float falling = gravity > 0 ? std::clamp((initial + maxFallSpeed) / gravity, 0.f, dt) : dt;
        delta.y += (initial + next) * .5f * falling + next * (dt - falling);
        if (!std::isfinite(dot(delta, delta)) || !std::isfinite(dot(center, center)))
            return fail("Invalid character displacement");
        const auto result = shape.moveOn(world, center, delta, filter, std::forward<Contact>(contact));
        auto end = result.position;
        end.y -= shape.height * .5f;
        const auto measured = mul(sub(end, feet), 1.f / dt);
        if (!finite(measured)) return fail("Invalid character velocity");

        const auto* base = followPlatform && result.grounded && result.ground ? platform(result.ground) : nullptr;
        if (base) {
            const auto r = base->rotation;
            auto local = sub(end, base->position);
            if (r.x || r.y || r.z) local = Levels::Basis(r).local(local);
            if (!finite(local)) return fail("Invalid character platform transform");
            platformLocal = local;
            platformFoot = end;
        }
        attached = base != nullptr;
        feet = end;
        velocity = measured;
        ground = result.ground;
        groundNormal = result.groundNormal;
        grounded = result.grounded;
        hitWall = ride.hitWall || result.hitWall;
        hitCeiling = ride.hitCeiling || result.hitCeiling;
        blocked = ride.blocked || result.blocked;
        stepped = result.stepped;
        verticalSpeed = grounded || blocked || (hitCeiling && next > 0) ? 0 : next;
        jumpRequested = hasRootMotion = false;
        rootMotion = {};
        initialized = true;
        return {};
    }
};

} // namespace Alpha::Engine::Physics
