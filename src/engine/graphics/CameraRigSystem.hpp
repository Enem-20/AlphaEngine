#pragma once

#include <Alpha/Engine/CameraMotion3D.hpp>
#if ALPHA_PHYSICS_3D && (ALPHA_SCENE_ADVANCED_PHYSICS || ALPHA_EDITOR)
#include <Alpha/Engine/AdvancedPhysics.hpp>
#endif

namespace Alpha::Engine {
namespace camera_detail {

// Query one line of sight. The sphere leaves room for the near plane.
// Ignore the tracked body, including its own mesh.
struct Sweep {
    Vec3 from, delta;
    float radius, distance;
    Physics::QueryFilter filter;
    float fraction{1};

    void test(const auto& world) {
        const auto hit = world.sphereCast(from, delta, radius, filter);
        if (hit) fraction = std::min(fraction, hit.distance / distance);
    }
    void testBody(const Physics::Collider3D& body) {
        // A level floor often spans the whole world. Its bounding sphere
        // cannot reject a camera travelling entirely above the top face.
        if (!body.rotation.x && !body.rotation.z) {
            const float half = body.half.y + body.radius + radius + .0001f;
            const float y = from.y - body.center.y;
            if ((y > half && y + delta.y > half) || (y < -half && y + delta.y < -half)) return;
        }
        test(Physics::Queries3D({&body, 1}));
    }
    Vec3 resolve(Vec3 end) const {
        using namespace Physics::query;
        return fraction >= 1 ? end : add(from, mul(delta, std::max(0.f, fraction - .001f / distance)));
    }
};

template<class Runtime, class Scenes>
struct Scene {
    Runtime& runtime;
    Scenes& scenes;

    // Do not fall back to a runtime handle when a stable ID is missing.
    // In particular, a streamed-out object's slot can be reused.
    unsigned sourceId(unsigned slot) const {
        const auto& level = scenes.currentLevel();
        if (level.sourceIds) return slot < level.count ? level.sourceIds[slot] : 0;
        auto* object = scenes.object(runtime, slot);
        return object ? unsigned(object->id()) : 0;
    }
    auto find(unsigned id) const -> decltype(scenes.object(runtime, 0)) {
        if constexpr (requires { scenes.currentLevel().sourceSlot(id); }) {
            const auto& level = scenes.currentLevel();
            if (level.sourceIds) {
                const auto slot = level.sourceSlot(id);
                auto* object = slot < level.count ? scenes.object(runtime, slot) : nullptr;
                return object && object->active() ? object : nullptr;
            }
        }
        if (id) for (unsigned i = 0; i < scenes.objectCount(); ++i) {
            if (sourceId(i) != id) continue;
            auto* object = scenes.object(runtime, i);
            return object && object->active() ? object : nullptr;
        }
        return nullptr;
    }
    unsigned zone(unsigned owner, Vec3 subject) const {
        if (!runtime.template mayHaveComponent<CameraZone3D>()) return 0;
        unsigned winner{}, key{};
        int priority{};
        for (unsigned i = 0; i < scenes.objectCount(); ++i) {
            auto* object = scenes.object(runtime, i);
            if (!object || !object->active()) continue;
            const auto* z = object->template getComponent<CameraZone3D>();
            if (!z || !z->enabled || !z->shot || (z->rig && z->rig != owner) || !z->valid()) continue;
            const auto id = sourceId(i);
            if (winner && (z->priority < priority || (z->priority == priority && id >= key))) continue;
            const auto& pose = object->transform();
            auto local = Physics::query::sub(subject, pose.position);
            const auto r = pose.rotation;
            if (r.x || r.y || r.z) local = Levels::Basis(r).local(local);
            if (std::abs(local.x) <= z->half.x && std::abs(local.y) <= z->half.y &&
                std::abs(local.z) <= z->half.z && find(z->shot)) {
                winner = z->shot;
                key = id;
                priority = z->priority;
            }
        }
        return winner;
    }
    Status cast(Sweep& sweep, std::uint64_t owner) const {
        using namespace Physics;
        if constexpr (requires { scenes.physics.queries3D(); }) {
            sweep.test(scenes.physics.queries3D());
            return {};
        }
        if (!(sweep.filter.mask & 1u)) return {};
        if (!runtime.template mayHaveComponent<RigidBody3D>()
#if ALPHA_PHYSICS_3D && (ALPHA_SCENE_ADVANCED_PHYSICS || ALPHA_EDITOR)
            && !runtime.template mayHaveComponent<MeshCollider3D>() && !runtime.template mayHaveComponent<ConvexCollider3D>()
#endif
        ) return {};
        // The ordinary scene has no persistent snapshot. A single pass needs
        // neither an array sized for the whole scene nor a second broad phase.
        for (unsigned i = 0; i < scenes.objectCount() && sweep.fraction > 0; ++i) {
            auto* item = scenes.object(runtime, i);
            if (!item || !item->active() || item->id() == owner || item->id() == sweep.filter.ignore) continue;
#if ALPHA_PHYSICS_3D && (ALPHA_SCENE_ADVANCED_PHYSICS || ALPHA_EDITOR)
            const auto* mesh = item->template getComponent<MeshCollider3D>();
            const auto* hull = item->template getComponent<ConvexCollider3D>();
            if (mesh || hull) {
                auto status = constraints::geometry(*item, runtime.resources(), [&](const CollisionGeometry& shape) -> Status {
                    if (!shape.valid(hull != nullptr)) return fail("Invalid camera collision geometry");
                    const auto ball = Collider3D::sphere(sweep.from, sweep.radius);
                    const auto hit = mesh ? shape.cast(ball, sweep.delta, *mesh) : shape.cast(ball, sweep.delta, *hull);
                    if (hit) sweep.fraction = std::min(sweep.fraction, hit.fraction);
                    return {};
                });
                if (!status) return status;
                continue;
            }
#endif
            Collider3D shape;
            if (shape.capture(*item)) sweep.testBody(shape);
        }
        return {};
    }
};

} // namespace camera_detail

struct CameraRigSystem {
    struct Features { bool shots{}, zones{}; };
    // Resolve paths by value. Generated scene data may use a different
    // catalogue for each level; no pointer to it is kept across frames.
    template<Features available = {true, true}>
    [[nodiscard]] static Status update(auto& runtime, auto& scenes, float dt, auto&& spline) {
        if (!FixedMath::nonnegative(dt)) return fail("Invalid camera time step");
        if (!runtime.template mayHaveComponent<CameraRig3D>()) return {};
        camera_detail::Scene world{runtime, scenes};
        return scenes.template each<CameraRig3D>(runtime, [&](unsigned slot, auto& output, CameraRig3D& rig) -> Status {
            auto* lens = output.template getComponent<Camera3D>();
            if (!lens) return fail("CameraRig3D requires Camera3D on the same object");
            if (!FixedMath::nonnegative(rig.radius)) return fail("Invalid CameraRig3D radius");
            auto* target = world.find(rig.target);
            if (rig.target && !target) return {}; // Target is inactive or outside the loaded region.
            if (target == &output) return fail("A camera cannot track itself");
            const auto* point = target ? &target->transform().position : nullptr;
            unsigned id = rig.shot;
            if constexpr (available.zones)
                if (!id && rig.zones && point) id = world.zone(world.sourceId(slot), *point);
            auto* anchor = world.find(id);
            if (id && !anchor) return {};
            if (anchor == &output) return fail("Camera shot cannot reference its own output");
            CameraShot3D fixed;
            const auto* shot = &rig.base;
            if (anchor) {
                if constexpr (available.shots) shot = anchor->template getComponent<CameraShot3D>();
                else shot = nullptr;
                if (!shot) {
                    const auto* other = anchor->template getComponent<Camera3D>();
                    if (!other || anchor->template getComponent<CameraRig3D>())
                        return fail("Expected CameraShot3D or a static Camera3D");
                    fixed.mode = CameraShot3D::Fixed;
                    fixed.lookAt = false;
                    fixed.fov = other->verticalFov;
                    fixed.blend = rig.base.blend;
                    shot = &fixed;
                }
            }
            const CameraMotion3D::Source source{*shot, id, anchor ? &anchor->transform() : nullptr, point,
                shot->mode == CameraShot3D::Rail ? spline(shot->spline) : Spline3D{}};
            auto limit = [&](Vec3 from, Vec3 end) -> Result<Vec3> {
                if (!rig.obstacles) return end;
                const auto delta = Physics::query::sub(end, from);
                const float length = Physics::query::length(delta);
                if (!std::isfinite(length)) return fail("Invalid camera sweep");
                if (length < 1.e-6f) return end;
                camera_detail::Sweep sweep{from, delta, rig.radius, length, {rig.obstacles, target ? target->id() : 0}};
                if (auto status = world.cast(sweep, output.id()); !status) return fail(status.error());
                return sweep.resolve(end);
            };
            return CameraMotion3D::step(rig.playback, output.transform(), *lens, source, dt, limit);
        });
    }
    template<Features available = {true, true}>
    [[nodiscard]] static Status update(auto& runtime, auto& scenes, float dt) {
        return update<available>(runtime, scenes, dt, [](unsigned) { return Spline3D{}; });
    }
};
} // namespace Alpha::Engine
