#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>

#include <Alpha/Engine/CharacterMotor.hpp>
#include <Alpha/Engine/CharacterLocomotion.hpp>
#if ALPHA_HAS_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/FrameProfiler.hpp>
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

namespace motor {
// Broad phase for upright capsules. Keep XZ in
// 1/64 units with a three-unit guard for coordinate/radius truncation and
// numerical clearance. Larger coordinates use the ordinary swept 3D solver.
struct Footprint {
    int left, right, back, front;
    static constexpr int limit = 1 << 20;
    static bool outside(int v) { return unsigned(v) + limit >= 2u * limit; }
    static constexpr Footprint unbounded() { return {-2 * limit - 4, 2 * limit + 4, -2 * limit - 4, 2 * limit + 4}; }
    static Footprint at(Vec3 p, float radius) {
        const int x = FixedMath::fromFloat<6>(p.x), z = FixedMath::fromFloat<6>(p.z);
        const int r = FixedMath::fromFloat<6>(radius);
        if (outside(x) || outside(z) || outside(r)) return unbounded();
        return {x - r - 3, x + r + 3, z - r - 3, z + r + 3};
    }
    static Footprint sweep(Vec3 from, Vec3 to, float radius) {
        return at(from, radius).include(at(to, radius));
    }
    bool intersects(Footprint other) const {
        return left <= other.right && right >= other.left && back <= other.front && front >= other.back;
    }
    Footprint include(Footprint other) const {
        return {std::min(left, other.left), std::max(right, other.right),
                std::min(back, other.back), std::max(front, other.front)};
    }
};
}

// One system per scene. Cache membership, never component pointers or
// borrowed geometry. A scene with no motors needs no collider buffers.
#if ALPHA_PS1
template<unsigned Actors = 12, unsigned Bodies = 32, bool Locomotion = ALPHA_HAS_CHARACTER_LOCOMOTION>
#else
template<unsigned Actors = 128, unsigned Bodies = 256, bool Locomotion = ALPHA_HAS_CHARACTER_LOCOMOTION>
#endif
class CharacterMotorSystem {
    static_assert(Actors && Bodies);
    using Id = decltype(std::declval<GameObject&>().id());
    // Keep the validated capsule for this step. Construct a rounded-box
    // proxy only after the spatial filter accepts an actual contact pair.
    struct Actor {
        Id id;
        Vec3 feet;
        CharacterController3D shape;
        Collider3D collider() const {
            auto center = feet;
            center.y += shape.height * .5f;
            return Collider3D::capsule(center, shape.radius, shape.height, id);
        }
    };
    struct Storage {
        Id actors[Actors], bodies[Bodies];
        Actor characters[Actors];
        Collider3D solids[Bodies];
#if ALPHA_PS1
        motor::Footprint actorBounds[Actors];
#else
        SpatialBounds actorBounds[Actors];
#endif
        SpatialBounds bodyBounds[Bodies];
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
        using FixedMath::orderKey;
        return orderKey(a.min.x) <= orderKey(b.max.x) && orderKey(a.max.x) >= orderKey(b.min.x) &&
               orderKey(a.min.z) <= orderKey(b.max.z) && orderKey(a.max.z) >= orderKey(b.min.z) &&
               orderKey(a.min.y) <= orderKey(b.max.y) && orderKey(a.max.y) >= orderKey(b.min.y);
#else
        return a.intersects(b);
#endif
    }

    static bool onSupport(const SpatialBounds& box, Vec3 a, Vec3 b) {
#if ALPHA_PS1
        auto inside = [](float lo, float hi, float a, float b) {
            // Unsigned differences cover both signed half-axes. Bounds and
            // endpoints are finite; the final velocity validation rejects
            // any overflow when integrating an unusually large stride.
            auto begin = FixedMath::orderKey(lo), extent = FixedMath::orderKey(hi) - begin;
            return FixedMath::orderKey(a) - begin <= extent && FixedMath::orderKey(b) - begin <= extent;
        };
        return inside(box.min.x, box.max.x, a.x, b.x) && inside(box.min.z, box.max.z, a.z, b.z);
#else
        return a.x >= box.min.x && a.x <= box.max.x && b.x >= box.min.x && b.x <= box.max.x &&
               a.z >= box.min.z && a.z <= box.max.z && b.z >= box.min.z && b.z <= box.max.z;
#endif
    }

    static bool validPosition(Vec3 p) {
#if ALPHA_PS1
        constexpr auto safe = std::bit_cast<unsigned>(0x1p63f);
        if (std::bit_cast<unsigned>(std::abs(p.x)) < safe && std::bit_cast<unsigned>(std::abs(p.y)) < safe &&
            std::bit_cast<unsigned>(std::abs(p.z)) < safe) return true;
#endif
        return std::isfinite(query::dot(p,p));
    }

    static SpatialBounds capsuleBounds(const Actor& value) {
        const auto actor = value.collider();
        return SpatialBounds::around(actor.center, {actor.radius, actor.half.y + actor.radius, actor.radius});
    }

    static auto actorBound(const Actor& actor) {
#if ALPHA_PS1
        return motor::Footprint::at(actor.feet, actor.shape.radius);
#else
        return capsuleBounds(actor);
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
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Physics", "CharacterMotor and capsule");
#endif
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
            if constexpr (Locomotion)
                if (auto* control = object->template getComponent<CharacterLocomotion>(); control && !control->valid())
                    return fail("Invalid character locomotion");
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
            if (auto* rig = object->template getComponent<Ragdoll3D>(); rig && rig->released) {
                // The dynamic skeleton owns the transform until recovery.
                motor->jumpRequested = motor->hasRootMotion = motor->attached = motor->initialized = false;
                motor->grounded = motor->hitWall = motor->hitCeiling = motor->blocked = motor->stepped = false;
                motor->ground = 0;
                motor->verticalSpeed = 0;
                motor->groundNormal = motor->rootMotion = motor->velocity = {};
                if constexpr (Locomotion)
                    if (auto* control = object->template getComponent<CharacterLocomotion>()) control->reset();
                continue;
            }
#endif
            data_->characters[active_++] = {object->id(), p, shape};
        }
        return {};
    }

    struct Snapshot { unsigned count; };
#if !ALPHA_PS1 && ALPHA_HAS_ADAPTIVE_UPDATE
    struct IndexedSnapshot {
        const IndexedQueries3D& queries;
        unsigned count;
        mutable const Collider3D* isolated{};
    };
#endif
    template<class Runtime, class Queries> struct World {
        static constexpr bool captured = std::is_same_v<Queries, Snapshot>;
#if !ALPHA_PS1 && ALPHA_HAS_ADAPTIVE_UPDATE
        static constexpr bool indexed = std::is_same_v<Queries, IndexedSnapshot>;
#else
        static constexpr bool indexed = false;
#endif
        Runtime& runtime;
        const Queries& bodies;
        Storage& data;
        unsigned surfaces, active;
        std::uint64_t self{};
        mutable Status status{};
        const Status& motionStatus() const { return status; }
        static constexpr bool mergeSupports = Locomotion && captured;
        struct Planes { unsigned count{}; };
        struct AllPlanes {};
        [[no_unique_address]] std::conditional_t<mergeSupports, Planes, AllPlanes> planes{};

        unsigned solids() const {
            if constexpr (captured || indexed) return bodies.count;
            else return 0;
        }

        // A road slab completely inside an earlier floor cannot be the
        // first contact from above. Keep every collider for ordinary casts,
        // including the carry sweep which explicitly ignores the support.
        void preparePlanes() requires (mergeSupports) {
            auto& count = planes.count;
            count = solids();
            if (count < 2) return;
            auto box = [](const Collider3D& c) {
                return !c.radius && !c.rotation.x && !c.rotation.y && !c.rotation.z;
            };
            const auto& first = data.solids[0];
            if (!box(first)) return;
            const auto& outer = data.bodyBounds[0];
            while (count > 1) {
                const auto& other = data.solids[count - 1];
                const auto& inner = data.bodyBounds[count - 1];
                if (other.layer != first.layer || !box(other) || inner.max.y != outer.max.y ||
                    inner.min.y < outer.min.y || !onSupport(outer,inner.min,inner.max)) break;
                --count;
            }
        }

        unsigned supports(std::uint64_t ignore) const {
            if constexpr (mergeSupports)
                return planes.count < solids() && ignore == data.solids[0].id ? solids() : planes.count;
            else return solids();
        }

        bool candidates(const SpatialBounds& reach, auto&& visit) const {
#if ALPHA_PS1
            if (active < 2) return false;
            const auto area = motor::Footprint::sweep(reach.min, reach.max, 0);
#endif
            for (unsigned i = 0; i < active; ++i) {
                if (data.characters[i].id == self) continue;
#if ALPHA_PS1
                if (!area.intersects(data.actorBounds[i])) continue;
                const auto bounds = capsuleBounds(data.characters[i]);
#else
                const auto& bounds = data.actorBounds[i];
#endif
                if (intersects(reach, bounds) && visit(i)) return true;
            }
            return false;
        }

        static SpatialBounds swept(Vec3 start, Vec3 end, float radius, float height,
                                   float skin = 0, float snap = 0) {
            const float xz = radius + .0001f, y = height * .5f + 2 * skin + .0001f;
            return {{std::min(start.x, end.x) - xz, std::min(start.y, end.y) - y - snap,
                     std::min(start.z, end.z) - xz},
                    {std::max(start.x, end.x) + xz, std::max(start.y, end.y) + y, std::max(start.z, end.z) + xz}};
        }

#if ALPHA_HAS_ADAPTIVE_UPDATE
        // A step sees one immutable set of supports. Agents standing on
        // the same plane can reuse its vertical solve when the controller
        // and local attachment height agree. Horizontal sweeps stay private.
        struct SupportPlane {
#if ALPHA_PS1
            unsigned index{~0u};
            float localY{}, height{}, skin{}, anchor{}, projected{};
#endif
            bool resolve(unsigned i, const CharacterController3D& shape, const Collider3D& platform,
                         float surface, float local, float& anchorY, float& endY) {
#if ALPHA_PS1
                auto bits = [](float f) { return std::bit_cast<unsigned>(f); };
                if (i == index && bits(local) == bits(localY) && bits(shape.height) == bits(height) &&
                    bits(shape.skin) == bits(skin)) {
                    anchorY = anchor;
                    endY = projected;
                    return true;
                }
#endif
                const auto r = platform.rotation;
                if (platform.radius || r.x || r.y || r.z) return false;
                const float half = shape.height * .5f;
                const float top = surface + half;
                anchorY = platform.center.y + local;
                if (std::abs(anchorY + half - top - shape.skin) > 1.e-5f) return false;
                endY = top + shape.skin - half;
#if ALPHA_PS1
                *this = {i, local, shape.height, shape.skin, anchorY, endY};
#endif
                return true;
            }
        };
        [[no_unique_address]] mutable SupportPlane plane{};

        // Follow a known horizontal support. Check the entire carrier and
        // drive sweep against the current snapshot, including
        // earlier actors' new positions. A second candidate, an edge, a
        // changed support or any non-planar motion requires the usual solve.
        bool follow(CharacterMotor& motor, Vec3& feet, float dt, float inverse, unsigned current,
                    bool deferred) const {
            using namespace query;
            const auto& shape = data.characters[current].shape;
            if (surfaces || motor.hitWall || motor.blocked || !motor.initialized || !motor.attached ||
                !motor.grounded || !motor.followPlatform ||
                !(motor.obstacles & 1u) || motor.jumpRequested || motor.rootMotion.y || motor.verticalSpeed ||
                motor.groundNormal.y != 1 || feet.x != motor.platformFoot.x || feet.y != motor.platformFoot.y ||
                feet.z != motor.platformFoot.z) return false;
            const auto count = supports(self);
            unsigned support{};
            while (support < count && data.solids[support].id != motor.ground) ++support;
            if (support == count) return false;
            const auto& platform = data.solids[support];
            auto supportBounds = [&]() -> decltype(auto) {
                if constexpr (indexed) return bounds(platform);
                else return (data.bodyBounds[support]);
            };
            const auto& box = supportBounds();
            float anchorY, endY;
            if (!plane.resolve(support, shape, platform, box.max.y, motor.platformLocal.y, anchorY, endY)) return false;
            const Vec3 anchor{platform.center.x + motor.platformLocal.x, anchorY, platform.center.z + motor.platformLocal.z};
            // Same anchor tolerance as CharacterMotor::step. Restrict the
            // shortcut to stationary floors and lifts, with no sideways carry.
            if (anchor.x != feet.x || anchor.z != feet.z || anchor.y != feet.y) {
                const auto carry = sub(anchor, feet);
                const auto travel = dot(carry, carry);
                if (!std::isfinite(travel) ||
                    (travel > 1.e-12f && (!deferred || carry.x || carry.z || count < solids()))) return false;
            }
            const auto stride = motor.hasRootMotion ? motor.rootMotion : mul(motor.desiredVelocity, dt);
            Vec3 end{feet.x + stride.x, endY, feet.z + stride.z};
            if (!onSupport(box, feet, end)) return false;
            const auto measured = mul(sub(end, feet), inverse);
            if (!finite(measured) || !validPosition(end)) return false;
            auto reach = [&] {
                const float pad = shape.radius + .0001f;
                const float drop = std::min(motor.gravity * dt, motor.maxFallSpeed) * dt;
                return SpatialBounds{
                    {std::min(feet.x, end.x) - pad, std::min(feet.y, end.y) - drop - shape.snapDistance - 2 * shape.skin - .001f,
                     std::min(feet.z, end.z) - pad},
                    {std::max(feet.x, end.x) + pad, std::max(feet.y, end.y) + shape.height + 2 * shape.skin + .001f,
                     std::max(feet.z, end.z) + pad}};
            };
#if ALPHA_PS1
            const auto projected = motor::Footprint::at(end, shape.radius);
            const auto area = data.actorBounds[current].include(projected);
            for (unsigned i = 0; i < active; ++i)
                if (i != current && area.intersects(data.actorBounds[i])) return false;
            if (count > 1) {
                const auto bounds = reach();
                for (unsigned i = 0; i < count; ++i)
                    if (i != support && intersects(bounds, data.bodyBounds[i])) return false;
            }
            data.actorBounds[current] = projected;
#else
            const auto sweep = reach();
            for (unsigned i = 0; i < active; ++i)
                if (data.characters[i].id != self && intersects(sweep, data.actorBounds[i])) return false;
            if constexpr (indexed) {
                // The index is owned by this very snapshot. An external
                // queries3D provider cannot make this guarantee.
                if (!bodies.queries.indexed() || !sweep.valid() ||
                    SpatialIndex(data.index).query(sweep, [&](unsigned i) { return i != support; })) return false;
                // Keep the indexed solver's rounding on long strides. The
                // only possible contact is the support, so the ordinary step
                // can cast against it directly without another BVH traversal.
                bodies.isolated = &platform;
                return false;
            } else {
                for (unsigned i = 0; i < count; ++i)
                    if (i != support && intersects(sweep, data.bodyBounds[i])) return false;
            }
#endif
            motor.platformLocal = sub(end, platform.center);
            motor.platformFoot = feet = end;
            motor.velocity = measured;
            motor.rootMotion = {};
            motor.hasRootMotion = false;
            motor.hitWall = motor.hitCeiling = motor.stepped = motor.blocked = false;
            return true;
        }
#endif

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

#if ALPHA_HAS_ADAPTIVE_UPDATE
        // The wall that stopped the lower leg is also a candidate for
        // the raised leg. If that very same face still blocks the capsule,
        // two full scene scans cannot turn this wall into a step.
        bool blocksStep(const QueryHit<3>& wall, Vec3 raised, Vec3 across, float radius, float height) const {
            if (!captured || surfaces || wall.index >= solids()) return false;
            QueryHit<3> hit;
            return faceCast(data.solids[wall.index], raised, across, radius, height, hit) && hit;
        }
#endif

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
                if (candidates(reach, [](unsigned) { return true; })) return false;
                const auto count = supports(filter.ignore);
                for (unsigned i = 0; i < count; ++i) {
                    const auto& body = data.solids[i];
                    const auto& box = data.bodyBounds[i];
                    if (body.id == filter.ignore || !intersects(reach, box)) continue;
                    const auto r = body.rotation;
                    if (floor != ~0u || body.radius || r.x || r.y || r.z ||
                        start.y - half < box.max.y - 1.e-5f || !onSupport(box, start, end))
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
            if constexpr (indexed)
                if (bodies.isolated)
                    return Queries3D({bodies.isolated, 1}).capsuleCast(start, delta, radius, height, filter, blockingOnly);
            QueryHit<3> best;
            auto include = [&](const QueryHit<3>& hit) {
                if (hit && (!best || hit.distance < best.distance ||
                            (hit.distance == best.distance && hit.penetration > best.penetration))) best = hit;
            };
            if constexpr (captured) {
                // Recheck the bound for each leg: depenetration, wall slides
                // and stair probes can all leave the initial swept volume.
                const auto reach = swept(start, query::add(start, delta), radius, height);
                auto test = [&](const Collider3D& shape, unsigned index) {
                    if (shape.id == filter.ignore || shape.id == self || !(shape.layer & filter.mask)) return;
                    QueryHit<3> hit;
                    if (!faceCast(shape, start, delta, radius, height, hit))
                        hit = Queries3D({&shape, 1}).capsuleCast(start, delta, radius, height, filter, blockingOnly);
                    if (hit) {
                        hit.index = index;
                        include(hit);
                    }
                };
                for (unsigned i = 0; i < solids(); ++i)
                    if (intersects(reach, data.bodyBounds[i])) test(data.solids[i], i);
                candidates(reach, [&](unsigned i) {
                    test(data.characters[i].collider(), solids() + i);
                    return false;
                });
            } else {
                if constexpr (indexed)
                    best = bodies.queries.capsuleCast(start, delta, radius, height, filter, blockingOnly);
                else best = bodies.capsuleCast(start, delta, radius, height, filter, blockingOnly);
                if (active > 1) {
                    const auto reach = swept(start, query::add(start, delta), radius, height);
                    candidates(reach, [&](unsigned i) {
                        auto shape = data.characters[i].collider();
                        auto hit = Queries3D({&shape, 1}).capsuleCast(start, delta, radius, height,
                                                                   {filter.mask, self}, blockingOnly);
                        if (hit) {
                            hit.index = i;
                            include(hit);
                        }
                        return false;
                    });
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
#if !ALPHA_PS1
        auto setup = FrameProfiler::zone(runtime, "Physics", "Collision bounds");
#endif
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
#if ALPHA_HAS_ADAPTIVE_UPDATE
        const float inverse = 1.f / dt;
#endif
        if constexpr (decltype(world)::captured) {
            for (unsigned i = 0; i < world.solids(); ++i) data_->bodyBounds[i] = bounds(data_->solids[i]);
        }
        if constexpr (decltype(world)::mergeSupports) world.preparePlanes();
        for (unsigned i = 0; i < active_; ++i) data_->actorBounds[i] = actorBound(data_->characters[i]);
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        data_->geometry.begin();
#endif
#if !ALPHA_PS1
        setup.finish();
        auto zone = FrameProfiler::zone(runtime, "Physics", "Character motion and contacts");
#endif
        for (unsigned i = 0; i < active_; ++i) {
            auto& actor = data_->characters[i];
            if constexpr (decltype(world)::indexed) queries.isolated = nullptr;
            world.self = actor.id;
            auto* object = runtime.findObject(actor.id);
            const auto& shape = actor.shape;
            auto* motor = object->template getComponent<CharacterMotor>();
#if !ALPHA_PS1 || (ALPHA_SCENE_NPCS && ALPHA_SCENE_DYNAMIC_NAVIGATION)
            if (auto* npc = object->template getComponent<AI::Npc>(); npc && npc->traversing) {
                motor->initialized = motor->attached = motor->grounded = false;
                motor->hitWall = motor->hitCeiling = motor->stepped = motor->blocked = false;
                motor->jumpRequested = motor->hasRootMotion = false;
                motor->ground = 0;
                motor->verticalSpeed = 0;
                motor->groundNormal = motor->desiredVelocity = motor->rootMotion = {};
                motor->velocity = npc->velocity;
                if constexpr (Locomotion)
                    if (auto* control = object->template getComponent<CharacterLocomotion>()) control->reset();
                continue;
            }
#endif
            auto feet = object->transform().position;
            bool followed = false;
            CharacterLocomotion* control = nullptr;
            if constexpr (Locomotion) control = object->template getComponent<CharacterLocomotion>();
#if ALPHA_HAS_ADAPTIVE_UPDATE
            if constexpr (decltype(world)::captured || decltype(world)::indexed) {
                const bool deferred = AdaptiveUpdate::deferred<&AdaptiveUpdate::physics>(*object) != nullptr;
                if (deferred || decltype(world)::captured) {
                    auto resolve = [&] { return world.follow(*motor, feet, dt, inverse, i, deferred); };
                    if constexpr (Locomotion) followed = control ? control->follow(*motor,resolve) : resolve();
                    else followed = resolve();
                }
            }
#endif
            if constexpr (Locomotion)
                if (!followed && control)
                    if (auto s = control->step(*motor, world, feet, dt, shape, actor.id, platform); !s) return s;
            if (!followed && !control) {
                auto next = *motor;
                auto result = next.step(world, feet, dt, shape, actor.id, platform);
                if (!world.status) return world.status;
                if (!result) return result;
                *motor = next;
            }
            object->transform().position = feet;
            // Later actors see the resolved position. This prevents two fast
            // approaching characters from passing through one another.
            actor.feet = feet;
#if ALPHA_PS1
            if (!followed && i + 1 < active_) data_->actorBounds[i] = actorBound(actor);
#else
            if (i + 1 < active_) data_->actorBounds[i] = actorBound(actor);
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_NPCS
            if (auto* npc = object->template getComponent<AI::Npc>()) npc->velocity = motor->velocity;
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
            if (solids >= 16 && data_->index.resizeStatic(solids)) {
                IndexedQueries3D queries(shapes, SpatialIndex(data_->index), [](unsigned) { return false; });
#if ALPHA_HAS_ADAPTIVE_UPDATE
                return simulate(runtime, dt, IndexedSnapshot{queries, solids});
#else
                return simulate(runtime, dt, queries);
#endif
            }
#endif
            return simulate(runtime, dt, Snapshot{solids});
        }
    }
};

} // namespace Alpha::Engine::Physics
