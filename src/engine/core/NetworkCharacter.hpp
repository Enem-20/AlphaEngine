#pragma once

#include <Alpha/Engine/AnimationMotionLink.hpp>
#include <Alpha/Engine/CharacterMotor.hpp>
#include <Alpha/Engine/Replication.hpp>

namespace Alpha::Engine::Net {

// In-place locomotion against a shared static level. Rig, capsule, movement
// constants, local object handles and animation assets never come from a peer.
struct Character {
    struct Input {
        static constexpr auto type = "Alpha.Net.CharacterInput.v1";
        signed char x{}, z{};
        bool jump{};
    };
    struct Clock {
        static constexpr auto type = "Alpha.Net.AnimationClock.v1";
        using Component = Clock;
        float time{};
#if !ALPHA_HAS_STATIC_REFLECTION
        static void members(auto& c, auto visit) { visit(c.time); }
#endif
    };
    struct State {
        static constexpr auto type = "Alpha.Net.Character.v1";
        struct Pose {
            using Component = Transform;
            Vec3 position{}, rotation{};
#if !ALPHA_HAS_STATIC_REFLECTION
            static void members(auto& c, auto visit) { visit(c.position, c.rotation); }
#endif
        } pose;
        struct Motor {
            using Component = Physics::CharacterMotor;
            Vec3 desiredVelocity{}, velocity{}, groundNormal{};
            float verticalSpeed{};
            bool initialized{}, grounded{}, hitWall{}, hitCeiling{}, stepped{}, blocked{};
#if !ALPHA_HAS_STATIC_REFLECTION
            static void members(auto& c, auto visit) {
                visit(c.desiredVelocity, c.velocity, c.groundNormal, c.verticalSpeed, c.initialized, c.grounded,
                      c.hitWall, c.hitCeiling, c.stepped, c.blocked);
            }
#endif
        } motor;
        struct Link {
            using Component = Animation::MotionLink;
            Vec3 velocity{};
            bool grounded{true};
            Animation::MotionLink::State state{};
#if !ALPHA_HAS_STATIC_REFLECTION
            static void members(auto& c, auto visit) { visit(c.velocity, c.grounded, c.state); }
#endif
        } link;
        struct AnimationState {
            using Component = Animator;
            unsigned clip{};
            bool tree{}, playing{true};
            float speed{1}, input0{}, input1{}, input2{}, input3{};
#if !ALPHA_HAS_STATIC_REFLECTION
            static void members(auto& c, auto visit) {
                visit(c.clip, c.tree, c.playing, c.speed, c.input0, c.input1, c.input2, c.input3);
            }
#endif
        } animation;
        Clock clock;
    };

    const Physics::Queries3D& world;
    const Animation::Rig& rig;
    float dt{1.f / 60};
    Physics::CharacterMotor tuning{};
    Physics::CharacterController3D capsule{};
    Animation::MotionLink motion{.rootMotion = false};

    static bool valid(Input input) { return input.x != -128 && input.z != -128; }
    bool valid(const State& state) const {
        using namespace Physics::query;
        const auto& motor = state.motor;
        const auto& anim = state.animation;
        auto bounded = [](Vec3 v, float limit) { return dot(v, v) <= limit * limit; };
        const auto duration = rig.duration({anim.clip, anim.tree});
        return bounded(state.pose.position, 100000) && bounded(state.pose.rotation, 360) &&
               bounded(motor.desiredVelocity, tuning.speed + .001f) &&
               bounded(motor.velocity, 1000) && bounded(motor.groundNormal, 1.01f) &&
               motor.verticalSpeed >= -tuning.maxFallSpeed && motor.verticalSpeed <= tuning.jumpSpeed &&
               state.link.state <= Animation::MotionLink::State::Jump && bounded(state.link.velocity, 1000) &&
               duration > 0 && state.clock.time >= 0 && state.clock.time <= duration &&
               anim.speed > 0 && anim.speed <= 16 && anim.input0 >= 0 && anim.input0 <= 1000 &&
               (anim.input1 == 0 || anim.input1 == 1) && std::abs(anim.input2) <= 1000 &&
               anim.input3 >= 0 && anim.input3 <= 1;
    }

    auto spawn(auto& runtime, unsigned) const -> Result<decltype(runtime.findObject(0))> {
        auto object = runtime.createObject("Player");
        if (!object) return fail(object.error());
        auto attach = [&](const auto& value) -> Status {
            if (auto s = (*object)->addComponent(value); !s) return fail(s.error());
            return {};
        };
        auto initialize = [&]() -> Status {
            if (auto s = attach(tuning); !s) return s;
            if (auto s = attach(capsule); !s) return s;
            if (auto s = attach(motion); !s) return s;
            if (auto s = attach(Animator{}); !s) return s;
            return attach(Clock{});
        };
        if (auto s = initialize(); !s) {
            if (auto cleanup = runtime.destroyObject((*object)->id()); !cleanup) return fail(cleanup.error());
            return fail(s.error());
        }
        return *object;
    }

    [[nodiscard]] Status step(State& state, Input input) const {
        if (!valid(input) || !(dt > 0 && dt <= 1) || motion.rootMotion || !motion.valid())
            return fail("Invalid network character configuration");
        auto motor = tuning;
        auto link = motion;
        Animator animator;
        Projection<State>::transfer<true>(state.motor, motor);
        Projection<State>::transfer<true>(state.link, link);
        Projection<State>::transfer<true>(state.animation, animator);
        motor.drive(input.x / 127.f, input.z / 127.f, input.jump);
        if (auto s = motor.step(world, state.pose.position, dt, capsule); !s) return s;
        if (input.x || input.z)
            state.pose.rotation.y = std::atan2(float(input.x), float(input.z)) / Levels::Basis::rad;
        link.select(animator, link.measure(motor, false));
        const auto target = link.target(rig, {});
        if (target != Animation::Target{animator.clip, animator.tree}) {
            state.clock.time = 0;
            animator.playing = true;
        }
        animator.clip = target.index;
        animator.tree = target.tree;
        Animation::Player player{.target = target, .time = state.clock.time, .speed = animator.speed,
                                 .playing = animator.playing};
        if (!player.advance(rig, dt)) return fail("Missing character animation");
        state.clock.time = player.time;
        animator.playing = player.playing;
        Projection<State>::transfer<false>(state.motor, motor);
        Projection<State>::transfer<false>(state.link, link);
        Projection<State>::transfer<false>(state.animation, animator);
        if (!valid(state)) return fail("Invalid simulated character");
        return {};
    }

    bool sample(const State& state, std::span<Animation::Pose> pose) const {
        if (!valid(state)) return false;
        const auto& a = state.animation;
        const float inputs[]{a.input0, a.input1, a.input2, a.input3};
        return Animation::sample(rig, {a.clip, a.tree}, state.clock.time, pose, inputs, 1,
                                 Animation::Matrix::from({state.pose.position, state.pose.rotation}));
    }

    static bool different(const State& a, const State& b) {
        using namespace Physics::query;
        const auto delta = sub(a.pose.position, b.pose.position);
        return dot(delta, delta) > .000001f || a.link.state != b.link.state;
    }
    State blend(const State& a, const State& b, float alpha) const {
        State result = a;
        auto pose = Animation::interpolate({a.pose.position, a.pose.rotation}, {b.pose.position, b.pose.rotation}, alpha);
        result.pose = {pose.position, pose.rotation};
        if (a.animation.clip == b.animation.clip && a.animation.tree == b.animation.tree) {
            const auto duration = rig.duration({a.animation.clip, a.animation.tree});
            float delta = b.clock.time - a.clock.time;
            if (delta < 0) delta += duration;
            result.clock.time += alpha * delta;
            if (result.clock.time > duration) result.clock.time -= duration;
        }
        return result;
    }
};

} // namespace Alpha::Engine::Net
