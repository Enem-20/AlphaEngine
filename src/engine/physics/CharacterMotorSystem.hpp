#pragma once

#include <Alpha/Engine/CharacterMotor.hpp>
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <bit>
#if !ALPHA_PS1 || ALPHA_SCENE_NPCS
#include <Alpha/Engine/NpcComponents.hpp>
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
#include <Alpha/Engine/AdvancedPhysics.hpp>
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
#include <Alpha/Engine/PhysicsEffects.hpp>
#endif

namespace Alpha::Engine::Physics {

// One system per scene. Cache membership, never component pointers or
// borrowed geometry. A scene with no motors needs no collider buffers.
#if ALPHA_PS1
template<unsigned Actors = 12, unsigned Bodies = 32>
#else
template<unsigned Actors = 128, unsigned Bodies = 256>
#endif
class CharacterMotorSystem {
    static_assert(Actors && Bodies);
    using Id = decltype(std::declval<GameObject&>().id());
    struct Storage {
        Id actors[Actors], bodies[Bodies];
        Collider3D characters[Actors], solids[Bodies];
        SpatialBounds actorBounds[Actors], bodyBounds[Bodies];
#if !ALPHA_PS1
        DynamicSpatialStorage index;
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        constraints::CollisionCache geometry;
#endif
    };
    static_assert(sizeof(Storage) <= ~0u);
    Storage* data_{};
    const void* owner_{};
    std::uint64_t revision_{};
    bool capture_{};
    unsigned count_{}, bodies_{}, surfaces_{}, active_{};

    static SpatialBounds bounds(const Collider3D& shape) {
        const auto r = shape.rotation;
        if (r.x || r.y || r.z) {
            // A conservative bound avoids building the rotation basis until
            // a nearby actor actually needs the exact oriented sweep.
            const float reach = shape.half.x + shape.half.y + shape.half.z + shape.radius;
            return SpatialBounds::around(shape.center, {reach, reach, reach});
        }
        return SpatialBounds::around(shape.center, query::add(shape.half, {shape.radius, shape.radius, shape.radius}));
    }

    static bool intersects(const SpatialBounds& a, const SpatialBounds& b) {
#if ALPHA_PS1
        // The R3000 has no FPU. Order finite IEEE-754 coordinates using
        // integer compares, reversing the negative half and merging ±0.
        auto key = [](float x) {
            const auto bits = std::bit_cast<unsigned>(x);
            return bits & 0x80000000u ? 0u - bits : bits ^ 0x80000000u;
        };
        return key(a.min.x) <= key(b.max.x) && key(a.max.x) >= key(b.min.x) &&
               key(a.min.z) <= key(b.max.z) && key(a.max.z) >= key(b.min.z) &&
               key(a.min.y) <= key(b.max.y) && key(a.max.y) >= key(b.min.y);
#else
        return a.intersects(b);
#endif
    }

    static CharacterController3D capsule(const auto& object) {
#if !ALPHA_PS1 || ALPHA_SCENE_NPCS
        if (auto* npc = object.template getComponent<AI::Npc>()) return npc->capsule(object);
#endif
        if (auto* shape = object.template getComponent<CharacterController3D>()) return *shape;
        return {};
    }

    Status collect(auto& runtime, float dt, bool capture) {
        active_ = 0;
        if (!(dt >= 0 && std::isfinite(dt))) return fail("Invalid character motor time step");
        if (!dt || !runtime.template mayHaveComponent<CharacterMotor>()) return {};
        const auto revision = runtime.membershipRevision();
        if (!revision) return fail(revision.error());
        if (owner_ != &runtime || revision_ != *revision || capture_ != capture) {
            owner_ = nullptr;
            count_ = bodies_ = surfaces_ = 0;
            bool any{};
            runtime.template each<CharacterMotor>([&](CharacterMotor&) { any = true; });
            if (any) {
                if (!data_) {
                    auto* memory = detail::sceneArena().allocate(sizeof(Storage));
                    if (!memory) return fail("Cannot reserve character motor storage");
                    data_ = ::new (memory) Storage{};
                }
                bool overflow{};
                runtime.template each<GameObject>([&](auto& object) {
                    if (object.template getComponent<CharacterMotor>()) {
                        if (count_ < Actors) data_->actors[count_++] = object.id();
                        else overflow = true;
                        return;
                    }
                    if (!capture) return;
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
                    // A mesh replaces its rigid-body proxy. Store surface IDs
                    // at the other end so body capacity remains a single limit.
                    if (object.template getComponent<MeshCollider3D>() || object.template getComponent<ConvexCollider3D>()) {
                        if (bodies_ + surfaces_ < Bodies) data_->bodies[Bodies - ++surfaces_] = object.id();
                        else overflow = true;
                        return;
                    }
#endif
                    if (object.template getComponent<RigidBody3D>()) {
                        if (bodies_ + surfaces_ < Bodies) data_->bodies[bodies_++] = object.id();
                        else overflow = true;
                    }
                });
                if (overflow) return fail("Character motor or obstacle capacity exceeded");
            }
            owner_ = &runtime;
            revision_ = *revision;
            capture_ = capture;
        }
        for (unsigned i = 0; i < count_; ++i) {
            auto* object = runtime.findObject(data_->actors[i]);
            if (!object || !object->active()) continue;
            auto* motor = object->template getComponent<CharacterMotor>();
            const auto shape = capsule(*object);
            auto p = object->transform().position;
            if (!motor || !motor->valid() || !shape.valid() || !query::finite(p))
                return fail("Invalid character motor or capsule");
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
            if (auto* rig = object->template getComponent<Ragdoll3D>(); rig && rig->released) {
                // The dynamic skeleton owns the transform until recovery.
                motor->jumpRequested = motor->hasRootMotion = motor->attached = motor->initialized = false;
                motor->grounded = motor->hitWall = motor->hitCeiling = motor->blocked = motor->stepped = false;
                motor->ground = 0;
                motor->verticalSpeed = 0;
                motor->groundNormal = motor->rootMotion = motor->velocity = {};
                continue;
            }
#endif
            p.y += shape.height * .5f;
            data_->characters[active_++] = Collider3D::capsule(p, shape.radius, shape.height, object->id());
        }
        return {};
    }

    struct Snapshot { unsigned count; };
    template<class Runtime, class Queries> struct World {
        static constexpr bool captured = std::is_same_v<Queries, Snapshot>;
        Runtime& runtime;
        const Queries& bodies;
        Storage& data;
        unsigned surfaces, active;
        std::uint64_t self{};
        mutable Status status{};

        unsigned solids() const {
            if constexpr (captured) return bodies.count;
            else return 0;
        }

        static SpatialBounds swept(Vec3 start, Vec3 end, float radius, float height,
                                   float skin = 0, float snap = 0) {
            const float xz = radius + .0001f, y = height * .5f + 2 * skin + .0001f;
            return {{std::min(start.x, end.x) - xz, std::min(start.y, end.y) - y - snap,
                     std::min(start.z, end.z) - xz},
                    {std::max(start.x, end.x) + xz, std::max(start.y, end.y) + y, std::max(start.z, end.z) + xz}};
        }

        // Extend the box by the capsule's vertical segment. The remaining
        // sphere sweep reduces to a plane intersection only while both
        // transverse projections stay inside that face. False asks for the
        // general distance solver (edges, overlaps, grazing and rotations).
        static bool faceCast(const Collider3D& box, Vec3 start, Vec3 delta, float radius, float height,
                             QueryHit<3>& hit) {
            if (box.radius || box.rotation.x || box.rotation.y || box.rotation.z) return false;
            const auto p = query::sub(start, box.center);
            auto extent = box.half;
            extent.y += height * .5f - radius;
            const auto axis = std::abs(p.x) > extent.x ? &Vec3::x :
                              std::abs(p.z) > extent.z ? &Vec3::z : &Vec3::y;
            const float gap = std::abs(p.*axis) - extent.*axis - radius;
            constexpr float tolerance = 1.e-5f;
            if (gap <= tolerance) return false;
            const float sign = p.*axis < 0 ? -1.f : 1.f;
            const float approach = -sign * (delta.*axis);
            if (approach + tolerance < gap) return true;
            if (approach < gap) return false;
            auto inside = [&](float Vec3::* other) {
                return other == axis || std::abs(p.*other) + std::abs(delta.*other) < extent.*other - tolerance;
            };
            if (!inside(&Vec3::x) || !inside(&Vec3::y) || !inside(&Vec3::z)) return false;
            hit.index = 0;
            hit.id = box.id;
            hit.normal.*axis = sign;
            hit.distance = gap / (approach * (1.f / query::length(delta)));
            return true;
        }

        // In open space, or wholly over one horizontal box face, the answer
        // is analytic. A single conservative sweep bound avoids repeating
        // every distance query for recovery, walking and snapping on PS1.
        // An edge, another candidate or an external world takes the full path.
        bool flatMotion(const CharacterController3D& shape, Vec3 start, Vec3 delta,
                        QueryFilter filter, CharacterMotion3D& out) const {
            using namespace query;
            if (!captured || surfaces) return false;
            const auto end = add(start, delta);
            const auto half = shape.height * .5f;
            const auto reach = swept(start, end, shape.radius, shape.height, shape.skin, shape.snapDistance);
            unsigned floor = ~0u;
            if (filter.mask & 1u) {
                for (unsigned i = 0; i < active; ++i)
                    if (data.characters[i].id != self && intersects(reach, data.actorBounds[i])) return false;
                for (unsigned i = 0; i < solids(); ++i) {
                    const auto& body = data.solids[i];
                    const auto& box = data.bodyBounds[i];
                    if (body.id == filter.ignore || !intersects(reach, box)) continue;
                    const auto r = body.rotation;
                    if (floor != ~0u || body.radius || r.x || r.y || r.z ||
                        start.y - half < box.max.y - 1.e-5f ||
                        start.x < box.min.x || start.x > box.max.x || end.x < box.min.x || end.x > box.max.x ||
                        start.z < box.min.z || start.z > box.max.z || end.z < box.min.z || end.z > box.max.z)
                        return false;
                    floor = i;
                }
            }
            out.position = end;
            if (floor != ~0u && delta.y <= 0) {
                const float top = data.bodyBounds[floor].max.y + half;
                const float snap = start.y <= top + shape.snapDistance + shape.skin + 1.e-5f ? shape.snapDistance : 0;
                if (end.y <= top + snap + 2 * shape.skin + 1.e-5f) {
                    out.position.y = top + shape.skin;
                    out.grounded = true;
                    out.ground = data.solids[floor].id;
                    out.groundNormal.y = 1;
                }
            }
            return true;
        }

#if ALPHA_PS1
        // Share the sweep loop across recovery, landing, sliding and step probes.
        [[gnu::noinline]]
#endif
        QueryHit<3> capsuleCast(Vec3 start, Vec3 delta, float radius, float height,
                                QueryFilter filter, bool blockingOnly) const {
            QueryHit<3> best;
            auto include = [&](const QueryHit<3>& hit) {
                if (hit && (!best || hit.distance < best.distance ||
                            (hit.distance == best.distance && hit.penetration > best.penetration))) best = hit;
            };
            if constexpr (captured) {
                // Recheck the bound for each leg: depenetration, wall slides
                // and stair probes can all leave the initial swept volume.
                const auto reach = swept(start, query::add(start, delta), radius, height);
                auto test = [&](const Collider3D& shape, const SpatialBounds& bounds, unsigned index) {
                    if (shape.id == filter.ignore || shape.id == self || !intersects(reach, bounds) ||
                        !(shape.layer & filter.mask)) return;
                    QueryHit<3> hit;
                    if (!faceCast(shape, start, delta, radius, height, hit))
                        hit = Queries3D({&shape, 1}).capsuleCast(start, delta, radius, height, filter, blockingOnly);
                    if (hit) {
                        hit.index = index;
                        include(hit);
                    }
                };
                for (unsigned i = 0; i < solids(); ++i) test(data.solids[i], data.bodyBounds[i], i);
                for (unsigned i = 0; i < active; ++i) test(data.characters[i], data.actorBounds[i], solids() + i);
            } else {
                best = bodies.capsuleCast(start, delta, radius, height, filter, blockingOnly);
                if (active > 1) {
                    const Queries3D characters({data.characters, active});
                    include(characters.capsuleCast(start, delta, radius, height, {filter.mask, self}, blockingOnly));
                }
            }
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
            if (!(filter.mask & 1u)) return best;
            for (unsigned i = 0; i < surfaces && status; ++i) {
                const auto id = data.bodies[Bodies - 1 - i];
                if (id == filter.ignore) continue;
                auto* object = runtime.findObject(id);
                if (!object || !object->active()) continue;
                const auto* mesh = object->template getComponent<MeshCollider3D>();
                const auto* hull = object->template getComponent<ConvexCollider3D>();
                const auto body = Collider3D::capsule(start, radius, height);
                status = constraints::geometry(*object, runtime.resources(), [&](const CollisionGeometry& surface) -> Status {
                    if (!surface.valid(hull != nullptr)) return fail("Invalid character collision geometry");
                    const auto hit = mesh ? surface.cast(body, delta, *mesh) : surface.cast(body, delta, *hull);
                    if (hit) include({i, id, {}, hit.normal, query::length(delta) * hit.fraction, hit.penetration});
                    return {};
                }, &data.geometry);
            }
#endif
            return best;
        }
    };

    Status simulate(auto& runtime, float dt, const auto& queries) {
        auto platform = [&](std::uint64_t id) -> const Transform* {
            const auto* object = runtime.findObject(id);
            if (!object || !object->active() || object->template getComponent<CharacterMotor>()) return nullptr;
            if (capture_ && !object->template getComponent<RigidBody3D>()) {
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
                if (object->template getComponent<MeshCollider3D>() || object->template getComponent<ConvexCollider3D>())
                    return &object->transform();
#endif
                return nullptr;
            }
            return &object->transform();
        };
        World world{runtime, queries, *data_, surfaces_, active_};
        if constexpr (decltype(world)::captured) {
            for (unsigned i = 0; i < world.solids(); ++i) data_->bodyBounds[i] = bounds(data_->solids[i]);
            for (unsigned i = 0; i < active_; ++i) data_->actorBounds[i] = bounds(data_->characters[i]);
        }
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        data_->geometry.begin();
#endif
        for (unsigned i = 0; i < active_; ++i) {
            auto& actor = data_->characters[i];
            world.self = actor.id;
            auto* object = runtime.findObject(actor.id);
            const auto shape = capsule(*object);
            auto* motor = object->template getComponent<CharacterMotor>();
            auto next = *motor;
            auto feet = object->transform().position;
            auto result = next.step(world, feet, dt, shape, actor.id, platform);
            if (!world.status) return world.status;
            if (!result) return result;
            *motor = next;
            object->transform().position = feet;
            // Later actors see the resolved position. This prevents two fast
            // approaching characters from passing through one another.
            actor.center = feet;
            actor.center.y += shape.height * .5f;
            if constexpr (decltype(world)::captured) data_->actorBounds[i] = bounds(actor);
#if !ALPHA_PS1 || ALPHA_SCENE_NPCS
            if (auto* npc = object->template getComponent<AI::Npc>()) npc->velocity = next.velocity;
#endif
        }
        return {};
    }

  public:
    CharacterMotorSystem() = default;
    CharacterMotorSystem(const CharacterMotorSystem&) = delete;
    CharacterMotorSystem& operator=(const CharacterMotorSystem&) = delete;
    ~CharacterMotorSystem() {
        if (data_) data_->~Storage();
        detail::sceneArena().release(data_);
    }
    unsigned active() const { return active_; }
    void invalidate() { owner_ = nullptr; active_ = 0; }

    template<bool Indexed>
    [[nodiscard]] Status step(auto& runtime, float dt, const PhysicsQueries<3, Indexed>& queries) {
        if (auto s = collect(runtime, dt, false); !s || !active_) return s;
        return simulate(runtime, dt, queries);
    }

    [[nodiscard]] Status update(auto& runtime, auto& scenes, float dt) {
        if constexpr (requires { scenes.physics.queries3D(); }) {
            if (auto s = collect(runtime, dt, false); !s || !active_) return s;
            return simulate(runtime, dt, scenes.physics.queries3D());
        } else {
            if (auto s = collect(runtime, dt, true); !s || !active_) return s;
            unsigned solids{};
            for (unsigned i = 0; i < bodies_; ++i) {
                auto* object = runtime.findObject(data_->bodies[i]);
                if (!object) continue;
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
                if (object->template getComponent<RagdollBone3D>() &&
                    object->template getComponent<RigidBody3D>()->fixed) continue;
#endif
                if (data_->solids[solids].capture(*object)) ++solids;
            }
#if !ALPHA_PS1
            const std::span<const Collider3D> shapes{data_->solids, solids};
            if (solids >= 16 && data_->index.resizeStatic(solids))
                return simulate(runtime, dt, IndexedQueries3D(shapes, SpatialIndex(data_->index), [](unsigned) { return false; }));
#endif
            return simulate(runtime, dt, Snapshot{solids});
        }
    }
};

} // namespace Alpha::Engine::Physics
