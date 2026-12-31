#pragma once

#include <Alpha/Engine/CharacterMotor.hpp>

namespace Alpha::Engine::Physics {

// Optional policy for the existing capsule motor. Intent belongs to the game,
// momentum belongs to the driver, measured velocity belongs to the solver.
struct CharacterLocomotion {
    static constexpr auto type = "Alpha.CharacterLocomotion.v1";
    enum class State : unsigned char { Idle, Walk, Run, Jump, DoubleJump, Fall, Slide, Dash };

    float acceleration{32}, braking{36}, airControl{.4f};
    float coyoteTime{.08f}, jumpBuffer{.1f};
    unsigned extraJumps{1};
    float dashSpeed{12}, dashDuration{.15f}, dashCooldown{.4f};
    bool airDash{true};
    float slideAngle{35}, slideSpeed{5};
    float walkSpeed{.08f}, runSpeed{2.5f};
    bool publishState{true};

    // This is also the complete replay/save state. No object or world handles.
    struct Motion {
        Vec3 intent{}, direction{0, 0, -1};
        float grace{}, buffered{}, burst{}, cooldown{};
        unsigned jumps{};
        State state{};
        bool dashRequested{};

        bool valid() const {
            return query::finite(intent) && query::finite(direction) &&
                   FixedMath::nonnegative(grace) && FixedMath::nonnegative(buffered) &&
                   FixedMath::nonnegative(burst) && FixedMath::nonnegative(cooldown) &&
                   state <= State::Dash;
        }
    } motion;

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("acceleration", v.acceleration);
        visit("braking", v.braking);
        visit("airControl", v.airControl);
        visit("coyoteTime", v.coyoteTime);
        visit("jumpBuffer", v.jumpBuffer);
        visit("extraJumps", v.extraJumps);
        visit("dashSpeed", v.dashSpeed);
        visit("dashDuration", v.dashDuration);
        visit("dashCooldown", v.dashCooldown);
        visit("airDash", v.airDash);
        visit("slideAngle", v.slideAngle);
        visit("slideSpeed", v.slideSpeed);
        visit("walkSpeed", v.walkSpeed);
        visit("runSpeed", v.runSpeed);
        visit("publishState", v.publishState);
    }

    bool valid() const {
        return FixedMath::nonnegative(acceleration) && FixedMath::nonnegative(braking) &&
               airControl >= 0 && airControl <= 1 && FixedMath::nonnegative(coyoteTime) &&
               FixedMath::nonnegative(jumpBuffer) && FixedMath::nonnegative(dashSpeed) &&
               FixedMath::nonnegative(dashDuration) && FixedMath::nonnegative(dashCooldown) &&
               slideAngle >= 0 && slideAngle < 90 && FixedMath::nonnegative(slideSpeed) &&
               FixedMath::positive(walkSpeed) && FixedMath::positive(runSpeed) &&
               runSpeed > walkSpeed && motion.valid();
    }

    void reset() { motion = {}; }
    void dash() { motion.dashRequested = true; }
    State state() const { return motion.state; }

  private:
    // Acceleration is radial, so diagonal input and reversals have the same
    // maximum change of speed as straight movement. Coasting has its own rate.
    void steer(Motion& next, Vec3 target, bool onGround, float dt) const {
        using namespace query;
        target.y = 0;
        const auto difference = sub(target, next.intent);
        const float square = dot(difference, difference);
        if (!square) return;
        const float rate = dot(difference, next.intent) < 0 ? braking : acceleration;
        const float limit = rate * dt * (onGround ? 1.f : airControl);
        next.intent = square <= limit * limit ? target :
                      add(next.intent, mul(difference, limit / std::sqrt(square)));
    }

    float burst(Motion& next, Vec3 target, bool onGround, float dt) const {
        using namespace query;
        if (!next.burst) {
            target.y = 0;
            const float square = dot(target, target);
            if (square > 1.e-8f) next.direction = target;
            if (next.dashRequested && !next.cooldown && dashSpeed && dashDuration && (onGround || airDash)) {
                next.direction = mul(next.direction, 1.f / length(next.direction));
                next.burst = dashDuration;
                next.cooldown = dashDuration + dashCooldown;
            }
        }
        next.dashRequested = false;
        next.cooldown = std::max(0.f, next.cooldown - dt);
        const float duration = std::min(next.burst, dt);
        next.burst -= duration;
        return duration;
    }

    Vec3 downhill(const CharacterMotor& motor) const {
        if (!slideSpeed || !motor.grounded) return {};
        const auto normal = motor.groundNormal;
        if (normal.y <= 0 || normal.y >= 1 || normal.y > std::cos(slideAngle * Levels::Basis::rad)) return {};
        // The horizontal normal already includes sin(slope).
        return {normal.x * slideSpeed, 0, normal.z * slideSpeed};
    }

    struct Contact {
        const CharacterLocomotion& settings;
        Motion& next;
        float dt;
        bool steep{};

        bool launch(bool supported) {
            if (!supported && !next.grace) {
                if (next.jumps >= settings.extraJumps) return false;
                ++next.jumps;
            } else next.jumps = 0;
            next.grace = next.buffered = 0;
            return true;
        }
        // The collision solver supplies the actual contact, including a mesh
        // or a moving platform. Never project uphill or through a second wall.
        bool slide(Vec3 normal, Vec3& remaining) {
            using namespace query;
            if (!settings.slideSpeed || remaining.y >= 0 ||
                normal.y > std::cos(settings.slideAngle * Levels::Basis::rad)) return false;
            auto tangent = sub(remaining, mul(normal, dot(normal, remaining)));
            if (tangent.y >= 0) return false;
            const float limit = settings.slideSpeed * dt;
            const float length2 = dot(tangent, tangent);
            if (length2 > limit * limit) tangent = mul(tangent, limit / std::sqrt(length2));
            remaining = tangent;
            steep = true;
            return true;
        }
    };

    State classify(const CharacterMotor& motor, const Motion& next, bool sliding, bool dashing) const {
        if (dashing) return State::Dash;
        if (sliding && (motor.grounded || motor.hitWall)) return State::Slide;
        if (!motor.grounded) {
            if (motor.verticalSpeed <= 0) return State::Fall;
            return next.jumps ? State::DoubleJump : State::Jump;
        }
        const auto v = motor.velocity;
        const float pace = v.x*v.x + v.z*v.z;
        if (pace >= runSpeed*runSpeed) return State::Run;
        return pace >= walkSpeed*walkSpeed ? State::Walk : State::Idle;
    }

  public:
    // A caller with a validated snapshot may offer an exact horizontal
    // solve. Only steady movement has no pending input or timer to consume.
    // On rejection the caller can run the ordinary step without rollback.
    bool follow(CharacterMotor& motor, auto&& resolve) {
        if (motion.dashRequested || motion.state == State::Dash || motion.burst || motion.cooldown || motion.buffered ||
            motor.jumpRequested || !motor.grounded || motor.groundNormal.y != 1 ||
            motion.intent.x != motor.desiredVelocity.x || motion.intent.z != motor.desiredVelocity.z)
            return false;
        if (!resolve()) return false;
        motion.jumps = 0;
        motion.grace = coyoteTime;
        motion.state = classify(motor, motion, false, false);
        return true;
    }

    // A failed sweep consumes neither one-shot commands nor time. Scene
    // adapters can reject a result if a collider failed to load during a cast.
    template<class Platform = CharacterMotor::NoPlatforms>
    [[nodiscard]] Status step(CharacterMotor& motor, const auto& world, Vec3& feet, float dt,
                              const CharacterController3D& shape = {}, std::uint64_t self = 0,
                              Platform platform = {}) {
        using namespace query;
        if (!(dt >= 0 && std::isfinite(dt)) || !valid() || !motor.valid() || !shape.valid() || !finite(feet))
            return fail("Invalid character locomotion or time step");
        if (!dt) return {};
        Motion next = motion;
        CharacterMotor candidate = motor;
        bool onGround = motor.grounded;
        if (!motor.initialized && (motor.desiredVelocity.x || motor.desiredVelocity.z ||
                                   (next.dashRequested && !airDash))) {
            auto center = feet;
            center.y += shape.height * .5f;
            onGround = shape.moveOn(world, center, {}, {motor.obstacles,self}).grounded;
        }
        if (motor.grounded) {
            next.grace = coyoteTime;
            next.jumps = 0;
        }
        if (motor.jumpRequested) next.buffered = jumpBuffer;
        candidate.jumpRequested |= next.buffered > 0;
        steer(next, motor.desiredVelocity, onGround, dt);
        const float duration = burst(next, motor.desiredVelocity, onGround, dt);
        const Vec3 slope = downhill(motor);
        const bool sliding = slope.x || slope.z;
        const Vec3 drive = add(next.intent, slope);
        candidate.desiredVelocity = drive;
        if (motor.hasRootMotion) {
            candidate.rootMotion.x += slope.x * dt;
            candidate.rootMotion.z += slope.z * dt;
        }
        if (duration) {
            // The last dash tick may be shorter than dt. Keep the authored
            // vertical track and sweep the combined stride exactly once.
            Vec3 delta = candidate.hasRootMotion ? candidate.rootMotion : mul(drive, dt);
            const float fraction = 1 - duration / dt;
            delta.x = delta.x * fraction + next.direction.x * dashSpeed * duration;
            delta.z = delta.z * fraction + next.direction.z * dashSpeed * duration;
            candidate.rootMotion = delta;
            candidate.hasRootMotion = true;
        }
        auto end = feet;
        Contact contact{*this, next, dt};
        if (auto s = candidate.step(world, end, dt, shape, self, platform, contact); !s) return s;
        if constexpr (requires { world.motionStatus(); })
            if (const auto& status = world.motionStatus(); !status) return fail(status.error());
        next.buffered = std::max(0.f, next.buffered - dt);
        if (candidate.grounded) {
            next.grace = coyoteTime;
            next.jumps = 0;
        } else next.grace = std::max(0.f, next.grace - dt);
        if (candidate.hitWall || candidate.blocked) next.burst = 0;
        if (contact.steep) candidate.verticalSpeed = std::max(candidate.verticalSpeed, -slideSpeed);
        next.state = classify(candidate, next, sliding || contact.steep, duration && !candidate.hitWall && !candidate.blocked);
        if (!next.valid()) return fail("Invalid character locomotion result");
        candidate.desiredVelocity = motor.desiredVelocity;
        motion = next;
        motor = candidate;
        feet = end;
        return {};
    }
};

} // namespace Alpha::Engine::Physics
