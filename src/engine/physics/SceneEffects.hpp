#pragma once

#include <Alpha/Engine/CollisionGeometry.hpp>
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/PhysicsEffects.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>

namespace Alpha::Engine::Physics {

// All durable state lives on the objects. A step borrows storage only for
// the current group. Every use resolves fresh object and body addresses.
class SceneEffects {
    template<class T>
    struct Scratch {
#if !ALPHA_PS1
        detail::GameBuffer<T, 0> buffer;
#endif
        Status use(unsigned count, auto run) {
#if ALPHA_PS1
            static_assert(std::is_trivially_destructible_v<T>);
            if (count > ~0u / sizeof(T)) return fail("Physics group too large");
            auto* memory = detail::frameArena().allocate(count * sizeof(T));
            if (!memory) return fail("Insufficient frame memory for physics group");
            auto result = run(std::span<T>(::new (memory) T[count], count));
            detail::frameArena().release(memory);
            return result;
#else
            if (!buffer.ensure(count)) return fail("Insufficient memory for physics group");
            return run(std::span<T>(buffer.data(), count));
#endif
        }
    };

    // Source IDs survive sorting and re-creation. A scene without an ID
    // table uses the same runtime-ID convention as Joint3D.
    template<class Find>
    struct Objects {
        unsigned count;
        Find& find;
        std::span<const unsigned> ids;

        unsigned id(unsigned slot, const GameObject& item) const {
            if (slot < ids.size()) return ids[slot];
            const auto runtime = unsigned(item.id());
            // A dynamically added root cannot take over a link authored for
            // a level object, including a currently unloaded one.
            if (runtime != item.id() || std::find(ids.begin(), ids.end(), runtime) != ids.end()) return 0;
            return runtime;
        }

        template<class T>
        unsigned members(unsigned owner, auto visit) const {
            unsigned n = 0;
            for (unsigned i = 0; i < count; ++i) {
                auto* item = find(i);
                if (!item) continue;
                auto* part = item->template getComponent<T>();
                if (!part) continue;
                unsigned target;
                if constexpr (std::is_same_v<T, RagdollBone3D>) target = part->root;
                else target = part->connected;
                if (target == owner) visit(n++, *item, *part, id(i, *item));
            }
            return n;
        }
        template<class T>
        unsigned size(unsigned owner) const { return members<T>(owner, [](unsigned, auto&, auto&, unsigned) {}); }
    };

#if ALPHA_SCENE_VEHICLES || ALPHA_EDITOR
    [[no_unique_address]] Scratch<VehicleWheel3D> wheels_;

    template<class Items, class Geometry>
    struct Road {
        const Items& items;
        Geometry& geometry;
        Status& status;

        QueryHit<3> sphereCast(Vec3 from, Vec3 motion, float radius, QueryFilter filter) const {
            const auto shape = Collider3D::sphere(from, radius);
            SweepContact nearest;
            for (unsigned i = 0; i < items.count && status; ++i) {
                auto* item = items.find(i);
                if (!item || !item->active() || item->id() == filter.ignore) continue;
                auto* mesh = item->template getComponent<MeshCollider3D>();
                auto* hull = item->template getComponent<ConvexCollider3D>();
                if (mesh || hull) {
                    status = geometry(*item, [&](const CollisionGeometry& data) -> Status {
                        if (!data.valid(hull != nullptr)) return fail("Invalid vehicle road geometry");
                        nearest.include(mesh ? data.cast(shape, motion, *mesh) : data.cast(shape, motion, *hull));
                        return {};
                    });
                } else {
                    Collider3D target;
                    if (!target.capture(*item)) continue;
                    nearest.include(narrow::against(shape, motion, target));
                }
            }
            if (!nearest) return {};
            return {.index = 0, .normal = nearest.normal, .distance = nearest.fraction * query::length(motion),
                    .penetration = nearest.penetration};
        }
    };

    Status drive(const auto& items, unsigned id, GameObject& chassis, Vehicle3D& vehicle, auto& geometry, float dt) {
        auto* body = chassis.getComponent<RigidBody3D>();
        if (!id || !body || body->fixed || !vehicle.valid()) return fail("Invalid vehicle ID or dynamic chassis");
        const auto n = items.template size<VehicleWheel3D>(id);
        if (n < vehicle.wheels) return {}; // Required members are still streaming.
        if (!n || (vehicle.wheels && n != vehicle.wheels)) return fail("Invalid vehicle wheel count");
        return wheels_.use(n, [&](std::span<VehicleWheel3D> wheels) -> Status {
            items.template members<VehicleWheel3D>(id, [&](unsigned i, auto&, auto& wheel, unsigned) {
                wheels[i] = wheel;
            });
            Status result;
            auto state = vehicle;
            auto pose = chassis.transform();
            auto rb = *body;
            if (!state.driveOn(Road{items, geometry, result}, pose, rb, wheels, state.input, dt, {.ignore = chassis.id()}))
                return fail("Invalid wheel, vehicle input or chassis");
            if (!result) return result;
            vehicle.yawRate = state.yawRate;
            chassis.transform().rotation = pose.rotation;
            *body = rb;
            items.template members<VehicleWheel3D>(id, [&](unsigned i, auto&, auto& wheel, unsigned) {
                wheel = wheels[i];
            });
            return {};
        });
    }
#endif

#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
    [[no_unique_address]] Scratch<RagdollPart3D> rig_;

    Status ragdoll(const auto& items, unsigned id, GameObject& root, Ragdoll3D& actor, float dt) {
        if (!id || !actor.valid()) return fail("Invalid ragdoll ID or state");
        const auto n = items.template size<RagdollBone3D>(id);
        if (n < actor.bones) return {};
        if (!n || (actor.bones && n != actor.bones)) return fail("Invalid ragdoll bone count");
        return rig_.use(n + 1, [&](std::span<RagdollPart3D> parts) -> Status {
            parts[0] = {&root.transform(), root.getComponent<RigidBody3D>(), -1, {}, id};
            bool ready = true, valid = true;
            items.template members<RagdollBone3D>(id, [&](unsigned i, auto& object, auto& bone, unsigned child) {
                if (!object.active()) ready = false;
                if (!child || !bone.valid()) valid = false;
                parts[i + 1] = {&object.transform(), object.template getComponent<RigidBody3D>(), -1, bone.joint, child};
            });
            if (!valid) return fail("Invalid ragdoll bone ID or joint");
            if (!ready) return {};
            // Breadth-first partition of the unsorted tail. A cycle, a
            // foreign parent or a self-link leaves an unreachable member.
            unsigned used = 1;
            for (unsigned parent = 0; parent < used; ++parent) {
                for (unsigned i = used; i <= n; ++i) {
                    if (parts[i].joint.connected <= 0 || unsigned(parts[i].joint.connected) != parts[parent].id)
                        continue;
                    parts[i].parent = int(parent);
                    std::swap(parts[i], parts[used++]);
                }
            }
            if (used != n + 1) return fail("Missing or cyclic ragdoll parent");
            if (actor.pending && actor.released) {
                if (!actor.freeze(parts)) return fail("Invalid ragdoll recovery");
                actor.pending = actor.released = false;
            } else if (actor.pending) {
                unsigned hit{};
                if (actor.hitId)
                    while (hit < used && parts[hit].id != actor.hitId) ++hit;
                if (!actor.release(parts, actor.velocity, hit, actor.kick)) return fail("Invalid ragdoll release");
                actor.pending = false;
                actor.released = true;
            } else if (!actor.solve(parts, dt)) return fail("Invalid ragdoll joint or body");
            return {};
        });
    }
#endif

#if ALPHA_SCENE_FRACTURES || ALPHA_EDITOR
    [[no_unique_address]] Scratch<GameObject*> pieces_;

    Status fracture(const auto& items, unsigned id, GameObject& object, Destructible3D& source) {
        if (!id || !source.valid()) return fail("Invalid destructible ID or state");
        const auto damage = source.pendingDamage;
        auto apply = [&](std::span<GameObject*> pieces) -> Status {
            auto result = source.impact(object, pieces, damage, source.point, source.impulse);
            if (!result) return fail(result.error());
            source.pendingDamage = 0;
            source.impulse = {};
            return {};
        };
        if (damage < source.integrity) return apply({});
        const auto n = items.template size<FracturePiece3D>(id);
        if (n < source.pieces) return {};
        if (!n || (source.pieces && n != source.pieces)) return fail("Invalid fracture piece count");
        return pieces_.use(n, [&](std::span<GameObject*> pieces) {
            items.template members<FracturePiece3D>(id, [&](unsigned i, auto& part, auto&, unsigned) {
                pieces[i] = &part;
            });
            return apply(pieces);
        });
    }
#endif

  public:
    enum : unsigned { Vehicles = 8, Ragdolls = 16, Fractures = 32, NewPieces = 64,
                      All = Vehicles | Ragdolls | Fractures | NewPieces };

    static unsigned features(const auto& item) {
        unsigned result{};
#if ALPHA_SCENE_VEHICLES || ALPHA_EDITOR
        if (item.template getComponent<Vehicle3D>()) result |= Vehicles;
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (item.template getComponent<Ragdoll3D>()) result |= Ragdolls;
#endif
#if ALPHA_SCENE_FRACTURES || ALPHA_EDITOR
        if (item.template getComponent<Destructible3D>()) result |= Fractures;
        if (auto* piece = item.template getComponent<FracturePiece3D>(); piece && !piece->initialized)
            result |= NewPieces;
#endif
        return result;
    }

    // Scene hierarchy propagation must not apply the parent's displacement
    // to an already integrated child or to an unbroken fragment's local pose.
    static bool ownsTransform(const auto& item) {
#if ALPHA_SCENE_VEHICLES || ALPHA_EDITOR
        if (item.template getComponent<VehicleWheel3D>()) return true;
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (item.template getComponent<RagdollBone3D>()) {
            auto* body = item.template getComponent<RigidBody3D>();
            if (body && !body->fixed) return true;
        }
#endif
#if ALPHA_SCENE_FRACTURES || ALPHA_EDITOR
        if (item.template getComponent<FracturePiece3D>()) return true;
#endif
        return false;
    }

    Status before(unsigned& flags, unsigned count, auto find, std::span<const unsigned> ids,
                  [[maybe_unused]] auto geometry, [[maybe_unused]] float dt) {
        Objects items{count, find, ids};
#if ALPHA_SCENE_FRACTURES || ALPHA_EDITOR
        if (flags & NewPieces) {
            for (unsigned i = 0; i < count; ++i)
                if (auto* item = find(i))
                    if (auto* piece = item->template getComponent<FracturePiece3D>(); piece && !piece->initialized)
                        piece->onSceneCreate(*item);
            flags &= ~NewPieces;
        }
#endif
        for (unsigned i = 0; i < count; ++i) {
            auto* item = find(i);
            if (!item || !item->active()) continue;
#if ALPHA_SCENE_FRACTURES || ALPHA_EDITOR
            if (flags & Fractures)
                if (auto* source = item->template getComponent<Destructible3D>(); source && source->pendingDamage) {
                    if (auto s = fracture(items, items.id(i, *item), *item, *source); !s) return s;
                    if (!item->active()) continue;
                }
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
            if (flags & Ragdolls)
                if (auto* actor = item->template getComponent<Ragdoll3D>(); actor && actor->pending)
                    if (auto s = ragdoll(items, items.id(i, *item), *item, *actor, dt); !s) return s;
#endif
#if ALPHA_SCENE_VEHICLES || ALPHA_EDITOR
            if (flags & Vehicles)
                if (auto* vehicle = item->template getComponent<Vehicle3D>())
                    if (auto s = drive(items, items.id(i, *item), *item, *vehicle, geometry, dt); !s) return s;
#endif
        }
        return {};
    }

    Status after(unsigned flags, unsigned count, auto find, std::span<const unsigned> ids, [[maybe_unused]] float dt) {
        if (!(flags & (Vehicles | Ragdolls))) return {};
        Objects items{count, find, ids};
        for (unsigned i = 0; i < count; ++i) {
            auto* item = find(i);
            if (!item || !item->active()) continue;
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
            if (flags & Ragdolls)
                if (auto* actor = item->template getComponent<Ragdoll3D>(); actor && actor->released)
                    if (auto s = ragdoll(items, items.id(i, *item), *item, *actor, dt); !s) return s;
#endif
#if ALPHA_SCENE_VEHICLES || ALPHA_EDITOR
            if ((flags & Vehicles) && item->template getComponent<Vehicle3D>())
                items.template members<VehicleWheel3D>(items.id(i,*item), [&](unsigned, auto& child, auto& wheel, unsigned) {
                    wheel.place(item->transform(), child.transform());
                });
#endif
        }
        return {};
    }
};
} // namespace Alpha::Engine::Physics
