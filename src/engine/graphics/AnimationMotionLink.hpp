#pragma once

#include <Alpha/Engine/AnimationMotion.hpp>
#include <Alpha/Engine/Animator.hpp>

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
    bool valid() const {
        return idle >= -1 && walk >= -1 && run >= -1 && jump >= -1 &&
               walkSpeed > 0 && runSpeed > walkSpeed && fade >= 0 && ragdollFade >= 0 &&
               std::isfinite(runSpeed + fade + ragdollFade) && std::isfinite(velocity.x*velocity.x + velocity.z*velocity.z) &&
               std::isfinite(velocity.y) && blend >= 0 && blend <= 1 && state <= State::Jump;
    }
    static float horizontal(Vec3 v) { return motion::horizontal(v); }
    float speed() const { return horizontal(velocity); }
    float weight() const { return blend * blend * (3 - 2 * blend); }

    // Keep the ramp reversible, including a second hit during recovery.
    void advance(float dt, bool released = false) {
        if (!(ragdoll || released || blend)) return;
        const float step = ragdollFade > 0 ? dt / ragdollFade : 1;
        blend = ragdoll || released ? std::min(1.f, blend + step) : std::max(0.f, blend - step);
    }
    // Hysteresis on deceleration keeps noisy contacts from restarting a fade.
    void select(Animator& animator, float pace) {
        if (!grounded) state = State::Jump;
        else if (pace >= runSpeed * (state == State::Run ? .9f : 1.f)) state = State::Run;
        else if (pace >= walkSpeed * (state == State::Walk || state == State::Run ? .8f : 1.f)) state = State::Walk;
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
}
