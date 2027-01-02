#pragma once

#include <Alpha/Engine/CollisionGeometry.hpp>
#include <Alpha/Engine/PhysicsJoints.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#if ALPHA_PHYSICS_3D && (ALPHA_SCENE_VEHICLES || ALPHA_SCENE_RAGDOLLS || ALPHA_SCENE_FRACTURES || ALPHA_EDITOR)
#include <Alpha/Engine/SceneEffects.hpp>
#define ALPHA_SCENE_PHYSICS_EFFECTS 1
#endif
#if ALPHA_PS1
#include <Alpha/Engine/detail/GameArenas.hpp>
#else
#include <unordered_map>
#include <vector>
#endif

namespace Alpha::Engine::Physics {

namespace constraints {
using namespace query;

// One index per distinct active immutable model, shared by its instances.
// Keep addresses only as integer cache keys. No resource can be pinned by
// physics after unloading a region. A version change forces a rebuild.
class CollisionCache {
#if ALPHA_PS1
    // Fixed-size cache must remain trivially copyable for scene rollback.
    struct Slot {
        std::uintptr_t key{};
        CollisionIndex index;
    } slots_[2];
    unsigned used_{};
#else
    struct Slot {
        CollisionIndex index;
        bool used{};
    };
    std::unordered_map<std::uintptr_t, Slot> slots_;
#endif

  public:
    void clear() {
#if ALPHA_PS1
        for (auto& slot : slots_) slot.index.clear();
        used_ = 0;
#else
        slots_.clear();
#endif
    }
    void begin() {
#if ALPHA_PS1
        used_ = 0;
#else
        for (auto it = slots_.begin(); it != slots_.end();) {
            if (!it->second.used) it = slots_.erase(it);
            else {
                it->second.used = false;
                ++it;
            }
        }
#endif
    }
    CollisionIndex* acquire(const Asset<Model>& asset) {
        const auto key = reinterpret_cast<std::uintptr_t>(asset.get());
#if ALPHA_PS1
        for (unsigned i = 0; i < used_; ++i)
            if (slots_[i].key == key) return &slots_[i].index;
        if (used_ == 2) return nullptr;
        auto& slot = slots_[used_++];
        slot.key = key;
#else
        auto& slot = slots_[key];
        slot.used = true;
#endif
        return &slot.index;
    }
};

// Resolve geometry once per collider per step. Asset ownership stays in this
// scope. Collision never retains a pointer into an unloadable mesh.
inline Status geometry(const auto& owner, const auto& resources, auto visit, CollisionCache* cache = nullptr) {
    auto pose = owner.transform();
    auto file = [&](const MeshRef& ref) -> Status {
        auto loaded = ref.load(resources);
        if (!loaded) return fail(loaded.error());
        if (!*loaded) return fail("Empty collider model");
        if (cache) {
            if (auto* index = cache->acquire(*loaded)) return visit(CollisionGeometry(*loaded, pose, *index));
        }
        return visit(CollisionGeometry(**loaded, pose));
    };
    if (auto* mesh = owner.template getComponent<MeshRenderer>()) return file(mesh->model);
    if (auto* d = owner.template getComponent<Drawable>(); d && d->space == "world") {
        pose.scale = narrow::product(pose.scale, {d->width, d->height, d->depth});
        if (!d->model.path.empty()) return file(d->model);
        if (!d->vertices.empty()) {
            const Model model{{d->vertices.data(), d->vertices.size()}, {d->indices.data(), d->indices.size()}};
            return visit(CollisionGeometry(model, pose));
        }
    }
    return fail("Mesh and convex colliders require a MeshRenderer or a world Drawable with model data");
}

template<unsigned D> Collider3D shape(const auto& obj, Vec3 position, float radius = 0) {
    Collider<D> shape;
    if (!shape.capture(obj)) return {};
    if (radius > 0) {
        shape.radius = radius;
        shape.half = {};
    }
    return {position, space(shape.half), shape.radius, shape.id, shape.layer, shape.rotation};
}

#if !ALPHA_PS1
// Build once per solver step, using the full travelled interval on both
// sides. Testing only an endpoint would miss two bodies crossing mid-step.
class SweepCandidates {
    DynamicSpatialStorage storage_;
    std::vector<unsigned> shots_;
    bool indexed_{};

  public:
    template<unsigned D>
    static SpatialBounds travelled(Collider3D body, Vec3 delta) {
        if constexpr (D == 2) body.center.z = delta.z = 0;
        auto box = body.bounds();
        auto end = SpatialBounds{add(box.min, delta), add(box.max, delta)};
        box.include(end);
        constexpr Vec3 skin{.0001f, .0001f, .0001f};
        box.min = sub(box.min, skin);
        box.max = add(box.max, skin);
        if constexpr (D == 2) box.min.z = box.max.z = 0;
        return box;
    }
    void clear() { shots_.clear(); }
    bool indexed() const { return indexed_; }
    void addShot(unsigned i) { shots_.push_back(i); }
    template<unsigned D>
    void build(auto&& bounds) {
        const auto count = unsigned(shots_.size());
        indexed_ = count >= 16 && storage_.resize(count) && SpatialIndex(storage_).build(count, [&](unsigned slot) {
            const unsigned i = shots_[slot];
            return SpatialItem{bounds(i), i, 1, true};
        }, D == 2 ? 64.f : 4.f);
    }
    // Small batches use the entire list. Once indexed, reuse its capacity for
    // the matching subset, which can never be larger than the initial list.
    template<unsigned D>
    std::span<const unsigned> query(const Collider3D& body, Vec3 delta) {
        if (indexed_) return query(travelled<D>(body, delta));
        return shots_;
    }
    std::span<const unsigned> query(const SpatialBounds& area) {
        shots_.clear();
        storage_.view().query(area, [&](unsigned i) { addShot(i); });
        return shots_;
    }
};
#endif

struct Step {
    Vec3 start{};
    float fraction{2}, penetration{};
    Vec3 normal{};
    using Index = std::conditional_t<GameLimits::dynamic || GameLimits::objects >= 65535, unsigned, std::uint16_t>;
    Index target{}, next{};
    void include(const SweepContact& hit, unsigned index) {
        if (hit && (hit.fraction < fraction || (hit.fraction == fraction && hit.penetration > penetration))) {
            fraction = hit.fraction;
            penetration = hit.penetration;
            normal = hit.normal;
            target = Index(index);
        }
    }
};

struct Surface {
    float friction{}, restitution{};
};
template<class Body> Surface material(const auto& object, const Body* rb) {
    if constexpr (std::is_same_v<Body, RigidBody3D>) {
        if (auto* mesh = object.template getComponent<MeshCollider3D>()) return {mesh->friction, mesh->restitution};
        if (auto* hull = object.template getComponent<ConvexCollider3D>()) return {hull->friction, hull->restitution};
    }
    return rb ? Surface{rb->friction, rb->restitution} : Surface{};
}

template<class Body>
void resolve(const Step& hit, Vec3 relative, Transform& a, Body& body, Transform& b, Body* other, Surface surface,
             float dt, float units, float skin) {
    const auto n = hit.normal;
    const auto wa = 1 / std::max(.001f, body.density);
    const auto wb = other && !other->fixed ? 1 / std::max(.001f, other->density) : 0.f;
    const auto moveA = wa / (wa + wb), moveB = wb / (wa + wb);
    const auto offset = mul(n, skin + hit.penetration - (1 - hit.fraction) * std::min(0.f, dot(relative, n)));
    a.position = add(a.position, mul(offset, moveA));
    if (wb) b.position = sub(b.position, mul(offset, moveB));
    const auto v = joint::velocity(body, units);
    const auto w = other ? joint::velocity(*other, units) : sub(v, mul(relative, 1 / dt));
    const auto speed = sub(v, w);
    const float approach = dot(speed, n);
    if (!(approach < 0)) return;
    auto change = mul(n, -approach * (1 + std::clamp(std::max(surface.restitution, body.restitution), 0.f, 1.f)));
    const auto slide = sub(speed, mul(n, approach));
    const auto friction = std::sqrt(std::max(0.f, body.friction * surface.friction));
    change = sub(change, mul(slide, std::min(1.f, friction * std::abs(approach) / std::max(length(slide), 1.e-7f))));
    joint::velocity(body, add(v, mul(change, moveA)), units);
    if (wb) joint::velocity(*other, sub(w, mul(change, moveB)), units);
}
} // namespace constraints

// Optional stage shared by the portable and native rigid body adapters. The
// primary solver integrates once. Sweeps use its actual endpoints, including
// gravity and damping. No CCD substepping or persistent backend handles.
class AdvancedPhysics {
    enum : unsigned { Mesh = 1, Continuous = 2, Joints = 4 };
    unsigned features_{};
#if ALPHA_SCENE_PHYSICS_EFFECTS
    [[no_unique_address]] SceneEffects effects_;
#endif
#if ALPHA_PS1
    constraints::Step* steps_{};
#else
    detail::GameBuffer<constraints::Step, GameLimits::dynamic ? 0 : GameLimits::objects> steps_;
    constraints::SweepCandidates candidates_;
#endif
    unsigned count_{};
#if ALPHA_PHYSICS_3D
    constraints::CollisionCache surfaces_;
#endif

    template<unsigned D> using Body = std::conditional_t<D == 2, RigidBody2D, RigidBody3D>;
    Vec3 motion(unsigned i, const auto& item) const { return query::sub(item.transform().position, steps_[i].start); }

    template<unsigned D> Status sweep(auto&& find, const auto& resources, float dt, float units) {
        using namespace constraints;
        auto active = [&](unsigned i) {
            auto* object = find(i);
            return object && object->active() ? object : nullptr;
        };
        auto mover = [&](auto& item) {
            auto* rb = item.template getComponent<Body<D>>();
            return rb && !rb->fixed;
        };
        // A sparse list keeps a handful of projectiles from causing a full
        // object scan for each obstacle. Reuse the step storage on both layers.
        unsigned first = count_;
#if !ALPHA_PS1
        candidates_.clear();
#endif
        for (unsigned i = count_; i--;) {
            auto* obj = active(i);
            if (!obj || !mover(*obj)) continue;
            auto* ccd = obj->template getComponent<ContinuousCollision>();
            if (!ccd && !(D == 3 && (features_ & Mesh))) continue;
            if (ccd && !ccd->valid()) return fail("Invalid continuous collision radius or skin");
#if !ALPHA_PS1
            candidates_.addShot(i);
#endif
            steps_[i].next = Step::Index(first);
            first = i;
        }
        if (first == count_) return {};
#if !ALPHA_PS1
        candidates_.build<D>([&](unsigned i) {
            auto* body = active(i);
            const auto* ccd = body->template getComponent<ContinuousCollision>();
            return SweepCandidates::travelled<D>(shape<D>(*body, steps_[i].start, ccd ? ccd->radius : 0),
                                                 motion(i, *body));
        });
#endif
#if ALPHA_PHYSICS_3D
        if constexpr (D == 3) surfaces_.begin();
#endif
        // Evaluate all candidate surfaces before applying any response. The
        // nearest hit wins even when the far wall was registered first.
        for (unsigned j = 0; j < count_; ++j) {
            auto* target = active(j);
            if (!target) continue;
#if ALPHA_PHYSICS_3D
            if constexpr (D == 3) {
                auto* mesh = target->template getComponent<MeshCollider3D>();
                auto* hull = target->template getComponent<ConvexCollider3D>();
                if (mesh || hull) {
                    auto* rb = target->template getComponent<RigidBody3D>();
                    if ((mesh && hull) || (mesh && !mesh->valid()) || (hull && !hull->valid()) || (rb && !rb->fixed))
                        return fail("A mesh or convex collider requires one non-dynamic surface");
                    auto status = geometry(*target, resources, [&](const CollisionGeometry& geometry) -> Status {
                        if (!geometry.valid(hull != nullptr)) return fail("Invalid collider mesh or triangle indices");
                        const auto travel = motion(j, *target);
                        auto test = [&](unsigned i) {
                            auto* obj = active(i);
                            auto* ccd = obj->template getComponent<ContinuousCollision>();
                            const auto shape3 = shape<3>(*obj, steps_[i].start, ccd ? ccd->radius : 0);
                            const auto delta = sub(motion(i, *obj), travel);
                            steps_[i].include(
                                mesh ? geometry.cast(shape3, delta, *mesh) : geometry.cast(shape3, delta, *hull), j);
                        };
#if !ALPHA_PS1
                        SpatialBounds area;
                        if (candidates_.indexed() && geometry.sweptBounds(travel, area)) {
                            for (unsigned i : candidates_.query(area)) test(i);
                            return {};
                        }
#endif
                        for (unsigned i = first; i < count_; i = steps_[i].next) test(i);
                        return {};
                    }, mesh ? &surfaces_ : nullptr);
                    if (!status) return status;
                    continue;
                }
            }
#endif
            if (!(features_ & Continuous) || !target->template getComponent<Body<D>>()) continue;
            auto obstacle = shape<D>(*target, steps_[j].start);
#if ALPHA_PS1
            for (unsigned i = first; i < count_; i = steps_[i].next) {
#else
            for (unsigned i : candidates_.query<D>(obstacle, motion(j, *target))) {
#endif
                if (i == j) continue;
                auto* obj = active(i);
                auto* ccd = obj->template getComponent<ContinuousCollision>();
                if (!ccd) continue;
                auto moving = shape<D>(*obj, steps_[i].start, ccd->radius);
                auto displacement = sub(motion(i, *obj), motion(j, *target));
                if constexpr (D == 2) moving.center.z = obstacle.center.z = displacement.z = 0;
                const auto hit = narrow::against(moving, displacement, obstacle);
                // The normal rigid body solver handles initial overlap.
                if (hit && (hit.fraction > 0 || !hit.penetration)) steps_[i].include(hit, j);
            }
        }
        for (unsigned i = first; i < count_; i = steps_[i].next) {
            auto& hit = steps_[i];
            if (hit.fraction > 1) continue;
            // Reciprocal CCD sweeps represent one exchange of momentum.
            if (hit.target < i && steps_[hit.target].fraction <= 1 && steps_[hit.target].target == i) continue;
            auto* obj = active(i);
            auto* target = active(hit.target);
            if (!obj || !target || !mover(*obj)) continue;
            auto& rb = *obj->template getComponent<Body<D>>();
            auto* other = target->template getComponent<Body<D>>();
            auto* ccd = obj->template getComponent<ContinuousCollision>();
            auto delta = sub(motion(i, *obj), motion(hit.target, *target));
            constraints::resolve(hit, delta, obj->transform(), rb, target->transform(), other, material(*target, other),
                                 dt, units, ccd ? ccd->skin : .0001f);
        }
        return {};
    }

    // Authored IDs are stable across reordering and reloading. A standalone
    // ScenePhysics without a source table uses runtime handles instead.
    unsigned targetSlot(unsigned id, auto&& find, std::span<const unsigned> sourceIds, auto& lookup) const {
        if (!sourceIds.empty()) {
            if constexpr (requires { lookup(id); }) {
                const auto slot = lookup(id);
                return slot < sourceIds.size() ? slot : count_;
            }
            for (unsigned i = 0; i < sourceIds.size(); ++i)
                if (sourceIds[i] == id) return i;
        } else {
            for (unsigned i = 0; i < count_; ++i)
                if (auto* target = find(i); target && target->id() == id) return i;
        }
        return count_;
    }

    template<unsigned D> Status joints(auto&& find, float dt, float units, std::span<const unsigned> sourceIds,
                                       auto& lookup) {
        for (unsigned i = 0; i < count_; ++i) {
            auto* object = find(i);
            if (!object || !object->active()) continue;
            const auto* j = object->template getComponent<Joint<D>>();
            if (!j) continue;
            auto* rb = object->template getComponent<Body<D>>();
            if (!rb || !j->valid()) return fail("Invalid joint or missing matching rigid body");
            decltype(object) partner = nullptr;
            if (j->connected > 0) {
                const auto slot = targetSlot(unsigned(j->connected), find, sourceIds, lookup);
                if (slot >= count_ || slot == i) return fail("Invalid joint target ID");
                partner = find(slot);
                // A valid slot may be temporarily absent during world streaming.
                if (!partner || !partner->active()) continue;
            }
            auto* linked = partner ? partner->template getComponent<Body<D>>() : nullptr;
            if (!solveJoint(*j, object->transform(), *rb, dt, partner ? &partner->transform() : nullptr, linked, units))
                return fail("Invalid joint configuration");
        }
        return {};
    }

  public:
    void reset() {
        features_ = 0;
        count_ = 0;
#if ALPHA_PHYSICS_3D
        surfaces_.clear();
#endif
    }
    void include(const auto& item) {
        if (item.template getComponent<ContinuousCollision>()) features_ |= Continuous;
#if ALPHA_PHYSICS_3D
        if (item.template getComponent<MeshCollider3D>() || item.template getComponent<ConvexCollider3D>())
            features_ |= Mesh;
        if (item.template getComponent<Joint3D>()) features_ |= Joints;
#if ALPHA_SCENE_PHYSICS_EFFECTS
        features_ |= SceneEffects::features(item);
#endif
#endif
#if ALPHA_PHYSICS_2D
        if (item.template getComponent<Joint2D>()) features_ |= Joints;
#endif
    }
    bool active() const { return features_ != 0; }
    // Reuse the desktop allocation. PS1 only needs a frame arena lease for
    // actual scene slots while sweeps run, never for a joint-only scene.
    Status withSteps(unsigned count, auto run) {
        count_ = count;
        if (!(features_ & (Mesh | Continuous)) || !count) return run();
#if ALPHA_PS1
        if (count > GameLimits::objects || count > ~0u / sizeof(constraints::Step))
            return fail("Too many bodies for collision sweeps");
        auto* storage = detail::frameArena().allocate(count * sizeof(constraints::Step));
        if (!storage) return fail("Insufficient frame memory for collision sweeps");
        steps_ = ::new (storage) constraints::Step[count];
        auto result = run();
        steps_ = nullptr;
        detail::frameArena().release(storage);
        return result;
#else
        if (!steps_.ensure(count)) return fail("Insufficient scene capacity for collision sweeps");
        return run();
#endif
    }
    void capture(auto&& find) {
        if (!(features_ & (Mesh | Continuous))) return;
        for (unsigned i = 0; i < count_; ++i) {
            steps_[i] = {};
            if (auto* object = find(i)) steps_[i].start = object->transform().position;
        }
    }
#if ALPHA_SCENE_PHYSICS_EFFECTS
    Status prepare(auto&& selected, const auto& resources, float dt, std::span<const unsigned> sourceIds) {
        if (!(features_ & SceneEffects::All)) return {};
        auto solid = [&](unsigned i) { return selected(3, i); };
        auto geometry = [&](const auto& object, auto visit) {
            return constraints::geometry(object, resources, visit, &surfaces_);
        };
        return effects_.before(features_, count_, solid, sourceIds, geometry, dt);
    }
#endif
    template<class Lookup = std::nullptr_t>
    Status resolve(auto&& selected, const auto& resources, float dt, float units,
                   std::span<const unsigned> sourceIds, [[maybe_unused]] Lookup lookup = {}) {
#if ALPHA_PHYSICS_2D
        auto flat = [&](unsigned i) { return selected(2, i); };
        if (features_ & Continuous) {
            if (auto status = sweep<2>(flat, resources, dt, units); !status) return status;
            for (unsigned i = 0; i < count_; ++i)
                steps_[i].fraction = 2;
        }
        if (features_ & Joints)
            if (auto status = joints<2>(flat, dt, units, sourceIds, lookup); !status) return status;
#endif
#if ALPHA_PHYSICS_3D
        auto solid = [&](unsigned i) { return selected(3, i); };
        if (features_ & (Mesh | Continuous)) {
            if (auto status = sweep<3>(solid, resources, dt, 1); !status) return status;
        }
        if (features_ & Joints)
            if (auto status = joints<3>(solid, dt, 1, sourceIds, lookup); !status) return status;
#if ALPHA_SCENE_PHYSICS_EFFECTS
        return effects_.after(features_, count_, solid, sourceIds, dt);
#endif
#endif
        return {};
    }
};
} // namespace Alpha::Engine::Physics
