#pragma once
#include <Alpha/Engine/FixedMath.hpp>

#include <Alpha/Engine/AnimationMotion.hpp>
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SimulationFeatures.hpp>
#if ALPHA_HAS_CHARACTER_LOCOMOTION
#include <Alpha/Engine/CharacterLocomotion.hpp>
#endif

namespace Alpha::Engine::Animation {
// The policy is independent of the movement source. A custom controller can
// supply velocity and grounded directly when there is no motor or NPC.
struct MotionLink {
    static constexpr auto type = "Alpha.MotionLink.v1";
    enum class State : unsigned char { Idle, Walk, Run, Jump };

    int idle{-1}, walk{-1}, run{-1}, jump{-1};
    float walkSpeed{.08f}, runSpeed{2.5f}, fade{.15f}, ragdollFade{.3f};
    bool automatic{true}, rootMotion{true}, ragdoll{};
    Vec3 velocity{};
    bool grounded{true};
    State state{};
    float blend{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("automatic", v.automatic);
        visit("idle", v.idle);
        visit("walk", v.walk);
        visit("run", v.run);
        visit("jump", v.jump);
        visit("walkSpeed", v.walkSpeed);
        visit("runSpeed", v.runSpeed);
        visit("fade", v.fade);
        visit("rootMotion", v.rootMotion);
        visit("ragdoll", v.ragdoll);
        visit("ragdollFade", v.ragdollFade);
    }
    static bool finiteSpeed(Vec3 velocity) {
#if ALPHA_PS1
        // Below 2^63 per axis the sum of squares cannot overflow binary32.
        constexpr unsigned bound = std::bit_cast<unsigned>(0x1p63f);
        if ((std::bit_cast<unsigned>(velocity.x)&0x7fffffffu) < bound &&
            (std::bit_cast<unsigned>(velocity.z)&0x7fffffffu) < bound) return true;
#endif
        return std::isfinite(velocity.x*velocity.x + velocity.z*velocity.z);
    }
    bool valid() const {
        return idle >= -1 && walk >= -1 && run >= -1 && jump >= -1 &&
               FixedMath::positive(walkSpeed) && runSpeed > walkSpeed &&
               FixedMath::nonnegative(fade) && FixedMath::nonnegative(ragdollFade) &&
               FixedMath::finiteSum(runSpeed, fade, ragdollFade) && finiteSpeed(velocity) &&
               std::isfinite(velocity.y) && FixedMath::nonnegative(blend) && blend <= 1 && state <= State::Jump;
    }
    static float horizontal(Vec3 v) { return motion::horizontal(v); }
    float speed() const { return horizontal(velocity); }
    float weight() const { return scalar::zero(blend) ? 0 : blend * blend * (3 - 2 * blend); }

    // Keep the ramp reversible, including a second hit during recovery.
    void advance(float dt, bool released = false) {
        if (!ragdoll && !released && scalar::zero(blend)) return;
        const float step = ragdollFade > 0 ? dt / ragdollFade : 1;
        blend = ragdoll || released ? std::min(1.f, blend + step) : std::max(0.f, blend - step);
    }
    // Hysteresis on deceleration keeps noisy contacts from restarting a fade.
    void select(Animator& animator, float pace) {
        if (!grounded) state = State::Jump;
        else if (pace >= (state == State::Run ? runSpeed * .9f : runSpeed)) state = State::Run;
        else if (pace >= (state == State::Walk || state == State::Run ? walkSpeed * .8f : walkSpeed)) state = State::Walk;
        else state = State::Idle;
        animator.input0 = pace;
        animator.input1 = grounded ? 1.f : 0.f;
        animator.input2 = velocity.y;
        animator.input3 = weight();
    }
    // A root-driven Idle has no measured velocity. Use intent to start a
    // stride in both the automatic policy and an authored transition graph.
    float measure(const auto& motor, bool driven) {
        velocity = motor.velocity;
        grounded = !motor.initialized || motor.grounded;
        return driven ? horizontal(motor.desiredVelocity) : speed();
    }
    Target target(const auto& rig, Target fallback) const {
        auto find = [&](int index, const char* title, const char* lower) {
            if (index >= 0) {
                fallback = {unsigned(index)};
                return true;
            }
            return rig.find(title, fallback) || rig.find(lower, fallback);
        };
        if (state == State::Jump && find(jump, "Jump", "jump")) return fallback;
        if (state == State::Run && find(run, "Run", "run")) return fallback;
        if ((state == State::Run || state == State::Walk) && find(walk, "Walk", "walk")) return fallback;
        find(idle, "Idle", "idle");
        return fallback;
    }
};

#if ALPHA_HAS_CHARACTER_LOCOMOTION
// An authored graph consumes input 3 directly. An automatic graph can add
// named clips one by one and use the usual MotionLink targets for the rest.
struct LocomotionBinding {
    const Physics::CharacterLocomotion* control;
    bool changed(const Animator& animator) const {
        return control && (!control->publishState || animator.input3 != float(control->state()));
    }
    void publish(Animator& animator) const {
        if (control && control->publishState) animator.input3 = float(control->state());
    }
    Target target(const auto& rig, Target fallback) const {
        if (!control) return fallback;
        using State = Physics::CharacterLocomotion::State;
        auto prefer = [&](const char* name, const char* lower) {
            Target value{};
            return rig.find(name, value) || rig.find(lower, value) ? value : fallback;
        };
        switch (control->state()) {
        case State::DoubleJump: return prefer("DoubleJump", "doublejump");
        case State::Fall: return prefer("Fall", "fall");
        case State::Slide: return prefer("Slide", "slide");
        case State::Dash: return prefer("Dash", "dash");
        default: return fallback;
        }
    }
};
#endif
}
