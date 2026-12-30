#pragma once
#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/SimulationFeatures.hpp>

#include <Alpha/Engine/AI.hpp>
#include <Alpha/Engine/CharacterController3D.hpp>
#if ALPHA_HAS_DYNAMIC_NAVIGATION
#include <Alpha/Engine/NavDynamic.hpp>
#endif

namespace Alpha::Engine::AI {

// The transform is the point between the feet, with forward along local -Z.
// All durable state belongs to ECS components. Paths and live object references
// can be discarded when a region leaves memory.
struct Npc {
    static constexpr auto type = "Alpha.Npc.v1";
    enum class Mode : unsigned char { Idle, Patrol, Waiting, Pursuit, Investigate, Blocked, Planning, Traversing };
    float speed{1.5f}, chaseSpeed{3}, stopDistance{.75f};
    float radius{.3f}, height{1.8f}, horizon{.6f};
    Perception perception{};
    unsigned obstacles{~0u};
    bool travel{};
    unsigned travellerKey{}; // Zero selects the authored source ID.

    Observation focus{};
    Vec3 velocity{};
    Mode mode{};
#if ALPHA_HAS_DYNAMIC_NAVIGATION
    // A committed crossing can outlive its source chunk. Store the directed
    // trajectory, never an index or a pointer into the resident mesh.
    bool traversing{};
    float elapsed{};
    Physics::NavLink crossing{.enabled = false};
#endif

    Physics::CharacterController3D capsule(const auto& object) const {
        if (auto* shape = object.template getComponent<Physics::CharacterController3D>()) return *shape;
        Physics::CharacterController3D shape{radius, height};
        if (radius < 2 * shape.skin) shape.skin = radius * .5f;
        return shape;
    }

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("speed", v.speed);
        visit("chaseSpeed", v.chaseSpeed);
        visit("stopDistance", v.stopDistance);
        visit("radius", v.radius);
        visit("height", v.height);
        visit("horizon", v.horizon);
        visit("sight", v.perception.sight);
        visit("minDot", v.perception.minDot);
        visit("hearing", v.perception.hearing);
        visit("remember", v.perception.remember);
        visit("targets", v.perception.targets);
        visit("occluders", v.perception.occluders);
        visit("obstacles", v.obstacles);
        visit("travel", v.travel);
        visit("travellerKey", v.travellerKey);
    }

    bool valid() const {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        if (crossing.enabled && (!crossing.valid() || !(elapsed >= 0 && elapsed <= crossing.duration + crossing.wait)))
            return false;
#endif
        const auto& p = perception;
        return FixedMath::nonnegative(speed) && FixedMath::nonnegative(chaseSpeed) &&
               FixedMath::nonnegative(stopDistance) && Physics::limits::capsule(radius, height) &&
               FixedMath::positive(horizon) && FixedMath::nonnegative(p.sight) && FixedMath::nonnegative(p.hearing) &&
               FixedMath::nonnegative(p.remember) && std::abs(p.minDot) <= 1 &&
               FixedMath::finiteSum(speed, chaseSpeed, stopDistance, height, horizon, p.sight, p.hearing, p.remember) &&
               Physics::query::finite(velocity) && Physics::query::finite(focus.position) &&
               FixedMath::nonnegative(focus.age) && focus.sense <= Observation::Sight && mode <= Mode::Traversing;
    }
};

struct NpcTarget {
    static constexpr auto type = "Alpha.NpcTarget.v1";
    unsigned layer{1};
    float noise{}, eyeHeight{1};
    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("layer", v.layer);
        visit("noise", v.noise);
        visit("eyeHeight", v.eyeHeight);
    }
    bool valid() const { return noise >= 0 && eyeHeight >= 0 && std::isfinite(noise + eyeHeight); }
};

struct Patrol {
    static constexpr auto type = "Alpha.Patrol.v1";
    std::array<Vec3, 4> points{};
    unsigned count{};
    float pause{};
    bool pingPong{};

    unsigned next{};
    float waiting{};
    bool reverse{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("count", v.count);
        visit("pause", v.pause);
        visit("pingPong", v.pingPong);
        visit("x1", v.points[0].x); visit("y1", v.points[0].y); visit("z1", v.points[0].z);
        visit("x2", v.points[1].x); visit("y2", v.points[1].y); visit("z2", v.points[1].z);
        visit("x3", v.points[2].x); visit("y3", v.points[2].y); visit("z3", v.points[2].z);
        visit("x4", v.points[3].x); visit("y4", v.points[3].y); visit("z4", v.points[3].z);
    }
    bool valid() const {
        if (count > points.size() || !(FixedMath::nonnegative(pause) && FixedMath::nonnegative(waiting) &&
                                       FixedMath::finiteSum(pause, waiting))) return false;
        for (unsigned i = 0; i < count; ++i)
            if (!Physics::query::finite(points[i])) return false;
        return true;
    }
    void advance() {
        waiting = pause;
        if (count < 2 || next >= count) next = 0;
        else if (!pingPong) next = (next + 1) % count;
        else {
            if (!next) reverse = false;
            if (next + 1 == count) reverse = true;
            next = reverse ? next - 1 : next + 1;
        }
    }
};

} // namespace Alpha::Engine::AI
