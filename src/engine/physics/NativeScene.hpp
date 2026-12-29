#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#if ALPHA_HAS_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif
#include <memory>
#include <vector>
#include <algorithm>
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
#include <Alpha/Engine/Physics2D.hpp>
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
#include <Alpha/Engine/Physics3D.hpp>
#endif

namespace Alpha::Engine::Physics {
namespace native {
inline constexpr float rad = 0.01745329252f;

template<class Adapter> class Layer {
    using World = typename Adapter::World;
    using Component = typename Adapter::Component;
    struct Entry {
        unsigned index;
        typename Adapter::Handle body;
        typename Adapter::Pose pose;
        Component previous;
        bool active{true};
#if ALPHA_HAS_ADAPTIVE_UPDATE
        bool sleeping{};
#endif
    };
    std::unique_ptr<World> world_;
    std::vector<Entry> entries_;
    Adapter adapter_;

  public:
    using Time = float;
    World& world() {
        if (!world_) world_ = std::make_unique<World>();
        return *world_;
    }
    void reset() {
        entries_.clear();
        world_.reset();
    }
    void inheritSettings(const Layer& other) { adapter_ = other.adapter_; }
    void pixelsPerUnit(float value) {
        if (!world_ && value >= .001f) adapter_.unit = value;
    }
    bool contains(unsigned index) const {
        return std::any_of(entries_.begin(), entries_.end(), [=](const Entry& e) { return e.index == index; });
    }
    void retain(auto&& keep) {
        std::erase_if(entries_, [&](Entry& e) {
            if (!adapter_.valid(e.body)) return true;
            if (keep(e.index)) return false;
            adapter_.destroy(*world_, e.body);
            return true;
        });
    }
    bool add(unsigned index, const Transform& t, const Component& rb, float width, float height) {
        auto body = adapter_.create(world(), t, rb, width, height);
        if (!adapter_.valid(body)) return false;
        if (!rb.fixed) adapter_.velocity(body, rb);
        entries_.push_back({index, body, adapter_.pose(t), rb});
        return true;
    }
    void tick(float dt, auto&& find) {
        if (!world_) return;
        auto removed = [&](Entry& e) {
            if (!adapter_.valid(e.body)) return true;
            auto* obj = find(e.index);
            auto* rb = obj ? obj->template getComponent<Component>() : nullptr;
            if (!rb) {
                adapter_.destroy(*world_, e.body);
                return true;
            }
            bool active = obj->active();
            if (active != e.active) adapter_.enable(e.body, active);
            e.active = active;
            if (!active) return false;
            auto pose = adapter_.pose(obj->transform());
            bool moved = pose != e.pose;
#if ALPHA_HAS_ADAPTIVE_UPDATE
            if constexpr (requires { adapter_.sleeping(e.body); }) {
                e.sleeping = false;
                if (!moved && !rb->fixed && !e.previous.fixed && adapter_.sleeping(e.body) &&
                    AdaptiveUpdate::deferred<&AdaptiveUpdate::physics>(*obj)) {
                    const auto& old = e.previous;
                    e.sleeping = rb->vx == old.vx && rb->vy == old.vy && rb->vz == old.vz &&
                                 rb->gravity == old.gravity && rb->lockRotation == old.lockRotation &&
                                 rb->density == old.density && rb->friction == old.friction &&
                                 rb->damping == old.damping && rb->restitution == old.restitution;
                    if (e.sleeping) return false;
                }
            }
#endif
            adapter_.update(e.body, *rb, e.previous, moved);
            if (moved) adapter_.move(e.body, pose);
            if (rb->fixed) {
                e.pose = pose;
                e.previous = *rb;
            } else e.previous.fixed = false;
            return false;
        };
        std::size_t kept = 0;
        for (auto& e : entries_) {
            if (removed(e)) continue;
            if (&entries_[kept] != &e) entries_[kept] = e;
            ++kept;
        }
        entries_.resize(kept);
        world_->step(dt);
        for (auto& e : entries_) {
            if (!e.active || e.previous.fixed) continue;
#if ALPHA_HAS_ADAPTIVE_UPDATE
            // A collision can wake the body during world_->step.
            if constexpr (requires { adapter_.sleeping(e.body); })
                if (e.sleeping && adapter_.sleeping(e.body)) continue;
#endif
            auto* obj = find(e.index);
            auto* rb = obj ? obj->template getComponent<Component>() : nullptr;
            if (!rb) continue;
            adapter_.read(e.body, obj->transform(), *rb);
            e.pose = adapter_.pose(obj->transform());
            e.previous = *rb;
        }
    }
};

#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
struct Plane {
    using World = World2D;
    using Component = RigidBody2D;
    using Handle = b2BodyId;
    struct Pose {
        float x, y, z;
        bool operator==(const Pose&) const = default;
    };
    float unit{16};
    static Pose pose(const Transform& t) { return {t.position.x, t.position.y, t.rotation.z}; }
    Handle create(World& world, const Transform& t, const Component& rb, float w, float h) const {
        auto id = world.create({t.position.x / unit, t.position.y / unit}, rb.fixed ? b2_staticBody : b2_dynamicBody,
                               t.rotation.z * rad, rb.gravity, rb.lockRotation, rb.damping);
        if (!valid(id)) return id;
        auto mat = World::surface(rb.friction, rb.restitution, rb.density);
        b2Vec2 size{w / unit, h / unit};
        auto shape = rb.circle ? World::disc(id, std::min(size.x, size.y) / 2, mat)
                     : rb.capsule ? World::capsule(id, size, mat) : World::rectangle(id, size, mat);
        if (!b2Shape_IsValid(shape)) {
            b2DestroyBody(id);
            return b2_nullBodyId;
        }
        return id;
    }
    static bool valid(Handle id) { return b2Body_IsValid(id); }
    static void destroy(World&, Handle id) { b2DestroyBody(id); }
    static void enable(Handle id, bool on) { on ? b2Body_Enable(id) : b2Body_Disable(id); }
    static void velocity(Handle id, const Component& rb) { b2Body_SetLinearVelocity(id, {rb.vx, rb.vy}); }
    void move(Handle id, Pose p) const { b2Body_SetTransform(id, {p.x / unit, p.y / unit}, b2MakeRot(p.z * rad)); }
    static void update(Handle id, const Component& rb, const Component& old, bool moved) {
        if (rb.fixed != old.fixed) b2Body_SetType(id, rb.fixed ? b2_staticBody : b2_dynamicBody);
        if (rb.gravity != old.gravity) b2Body_SetGravityScale(id, rb.gravity);
        if (rb.lockRotation != old.lockRotation) b2Body_SetFixedRotation(id, rb.lockRotation);
        if (rb.damping != old.damping) b2Body_SetLinearDamping(id, std::max(0.f, rb.damping));
        if (rb.friction != old.friction || rb.restitution != old.restitution || rb.density != old.density) {
            b2ShapeId shape;
            if (b2Body_GetShapes(id, &shape, 1)) {
                auto mat = World::surface(rb.friction, rb.restitution, rb.density);
                b2Shape_SetFriction(shape, mat.material.friction);
                b2Shape_SetRestitution(shape, mat.material.restitution);
                b2Shape_SetDensity(shape, mat.density, true);
            }
        }
        if (!rb.fixed && (old.fixed || rb.vx != old.vx || rb.vy != old.vy)) velocity(id, rb);
        if (!rb.fixed && (moved || rb.gravity != old.gravity)) b2Body_SetAwake(id, true);
    }
    void read(Handle id, Transform& t, Component& rb) const {
        auto p = b2Body_GetPosition(id);
        t.position.x = p.x * unit;
        t.position.y = p.y * unit;
        t.rotation.z = b2Rot_GetAngle(b2Body_GetRotation(id)) / rad;
        auto v = b2Body_GetLinearVelocity(id);
        rb.vx = v.x;
        rb.vy = v.y;
    }
};
#endif

#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
struct Space {
    using World = World3D;
    using Component = RigidBody3D;
    using Handle = reactphysics3d::RigidBody*;
    using Type = reactphysics3d::BodyType;
    struct Pose {
        float x, y, z, rx, ry, rz;
        bool operator==(const Pose&) const = default;
    };
    static Pose pose(const Transform& t) {
        return {t.position.x, t.position.y, t.position.z, t.rotation.x, t.rotation.y, t.rotation.z};
    }
    static Handle create(World& world, const Transform& t, const Component& rb, float, float) {
        auto p = pose(t);
        return world.create({p.x,p.y,p.z}, {p.rx*rad,p.ry*rad,p.rz*rad}, {t.scale.x,t.scale.y,t.scale.z},
                            rb.fixed ? Type::STATIC : Type::DYNAMIC, rb.sphere, rb.density, rb.friction,
                            rb.restitution, rb.gravity, rb.lockRotation, rb.damping, rb.capsule);
    }
    static bool valid(Handle body) { return body != nullptr; }
    static bool sleeping(Handle body) { return body->isSleeping(); }
    static void destroy(World& world, Handle body) { world.world().destroyRigidBody(body); }
    static void enable(Handle body, bool on) { body->setIsActive(on); }
    static void velocity(Handle body, const Component& rb) { body->setLinearVelocity({rb.vx, rb.vy, rb.vz}); }
    static void move(Handle body, Pose p) {
        body->setTransform({{p.x,p.y,p.z}, reactphysics3d::Quaternion::fromEulerAngles(p.rx*rad,p.ry*rad,p.rz*rad)});
    }
    static void update(Handle body, const Component& rb, const Component& old, bool moved) {
        if (rb.fixed != old.fixed) body->setType(rb.fixed ? Type::STATIC : Type::DYNAMIC);
        if (rb.gravity != old.gravity) body->enableGravity(rb.gravity);
        if (rb.lockRotation != old.lockRotation) {
            float f = rb.lockRotation ? 0.f : 1.f;
            body->setAngularLockAxisFactor({f,f,f});
            if (rb.lockRotation) body->setAngularVelocity({0,0,0});
        }
        if (rb.damping != old.damping) body->setLinearDamping(std::max(0.f, rb.damping));
        if (rb.friction != old.friction || rb.restitution != old.restitution || rb.density != old.density) {
            auto& mat = body->getCollider(0)->getMaterial();
            mat.setFrictionCoefficient(std::clamp(rb.friction, 0.f, 10.f));
            mat.setBounciness(std::clamp(rb.restitution, 0.f, 1.f));
            mat.setMassDensity(std::clamp(rb.density, .001f, 1e5f));
            body->updateMassPropertiesFromColliders();
        }
        if (!rb.fixed && (old.fixed || rb.vx != old.vx || rb.vy != old.vy || rb.vz != old.vz)) velocity(body, rb);
        if (!rb.fixed && (moved || rb.gravity != old.gravity)) body->setIsSleeping(false);
    }
    static void read(Handle body, Transform& t, Component& rb) {
        const auto& p = body->getTransform();
        auto a = World::angles(p.getOrientation());
        t.position = {p.getPosition().x, p.getPosition().y, p.getPosition().z};
        t.rotation = {a.x / rad, a.y / rad, a.z / rad};
        auto v = body->getLinearVelocity();
        rb.vx = v.x;
        rb.vy = v.y;
        rb.vz = v.z;
    }
};
#endif
}
}
