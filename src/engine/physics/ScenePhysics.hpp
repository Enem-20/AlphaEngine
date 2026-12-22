#pragma once

#include <Alpha/Engine/Game.hpp>
#include <cmath>
#include <Alpha/Engine/RigidBody.hpp>
#if ALPHA_PORTABLE_2D || ALPHA_PORTABLE_3D
#include <Alpha/Engine/PortableScene.hpp>
#endif
#if (ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D) || (ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D)
#include <memory>
#include <algorithm>
#include <vector>
#endif
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
#include <Alpha/Engine/Physics2D.hpp>
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
#include <Alpha/Engine/Physics3D.hpp>
#endif

namespace Alpha::Engine::Physics {
class ScenePhysics {
    using Object = Alpha::Engine::GameObject;
    static constexpr float rad = 0.01745329252f;
    float elapsed_{};
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
    using Plane = Alpha::Engine::Physics::World2D;
    std::unique_ptr<Plane> plane_;
    struct Flat {
        unsigned index;
        b2BodyId id;
        bool fixed;
    };
    std::vector<Flat> flat_;
    float unit_{16};
    b2Vec2 position(const Transform& t) const { return {t.position.x / unit_, t.position.y / unit_}; }
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
    using World = Alpha::Engine::Physics::World3D;
    std::unique_ptr<World> world_;
    struct Solid {
        unsigned index;
        reactphysics3d::RigidBody* body;
        bool fixed;
    };
    std::vector<Solid> solids_;
    static reactphysics3d::Vector3 vector(Alpha::Engine::Vec3 p, float factor = 1) {
        return {p.x * factor, p.y * factor, p.z * factor};
    }
#endif

  public:
#if ALPHA_PORTABLE_2D
    PortableLayer<2, RigidBody2D> flat;
    auto& plane() { return flat; }
    void pixelsPerUnit(float n) { flat.pixelsPerUnit(n); }
#endif
#if ALPHA_PORTABLE_3D
    PortableLayer<3, RigidBody3D> solid;
#endif
    void reset() {
        elapsed_ = 0;
#if ALPHA_PORTABLE_2D
        flat.reset();
#elif ALPHA_PHYSICS_2D
        flat_.clear();
        plane_.reset();
#endif
#if ALPHA_PORTABLE_3D
        solid.reset();
#elif ALPHA_PHYSICS_3D
        solids_.clear();
        world_.reset();
#endif
    }
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
    Plane& plane() {
        if (!plane_)
            plane_ = std::make_unique<Plane>();
        return *plane_;
    }
    void pixelsPerUnit(float n) {
        if (!plane_ && n > 0)
            unit_ = n;
    }
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
    World& space() {
        if (!world_)
            world_ = std::make_unique<World>();
        return *world_;
    }
#endif
    bool add(unsigned index, Object& item, bool spatial, float width = 0, float height = 0) {
        const auto& t = item.transform();
#if ALPHA_PORTABLE_2D
        if (auto* rb = item.getComponent<RigidBody2D>(); rb && !spatial)
            return flat.add(index, t, *rb, width, height);
#endif
#if ALPHA_PORTABLE_3D
        if (auto* rb = item.getComponent<RigidBody3D>(); rb && spatial)
            return solid.add(index, t, *rb, width, height);
#endif
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
        if (auto* rb = item.getComponent<RigidBody2D>(); rb && !spatial) {
            auto body = plane().create(position(t), rb->fixed ? b2_staticBody : b2_dynamicBody,
                                       t.rotation.z * rad, rb->gravity, rb->lockRotation, rb->damping);
            auto mat = Plane::surface(rb->friction, rb->restitution, rb->density);
            b2Vec2 size{width / unit_, height / unit_};
            if (rb->circle)
                Plane::disc(body, std::min(size.x, size.y) / 2, mat);
            else if (rb->capsule)
                Plane::capsule(body, size, mat);
            else
                Plane::rectangle(body, size, mat);
            if (!rb->fixed)
                b2Body_SetLinearVelocity(body, {rb->vx, rb->vy});
            flat_.push_back({index, body, rb->fixed});
        }
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
        if (auto* rb = item.getComponent<RigidBody3D>(); rb && spatial) {
            using namespace reactphysics3d;
            auto* body =
                space().create(vector(t.position), vector(t.rotation, rad), vector(t.scale),
                               rb->fixed ? BodyType::STATIC : BodyType::DYNAMIC, rb->sphere, rb->density,
                               rb->friction, rb->restitution, rb->gravity, rb->lockRotation, rb->damping);
            if (!rb->fixed)
                body->setLinearVelocity({rb->vx, rb->vy, rb->vz});
            solids_.push_back({index, body, rb->fixed});
        }
#endif
        return true;
    }

    void advance(float dt, auto&& find, auto&& before, float step = 1.f / 60) {
        if (!(step >= .0001f && step <= 1.f) || !(dt >= 0) || !std::isfinite(dt))
            return;
        elapsed_ += dt < .1f ? dt : .1f;
        while (elapsed_ >= step) {
            elapsed_ -= step;
            before(step);
#if ALPHA_PORTABLE_2D
            flat.tick(SceneScalar(step), find);
#endif
#if ALPHA_PORTABLE_3D
            solid.tick(SceneScalar(step), find);
#endif
#if ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D
            for (auto& b : flat_) {
                auto* obj = find(b.index);
                if (!obj || !obj->template getComponent<RigidBody2D>()) {
                    if (b2Body_IsValid(b.id))
                        b2DestroyBody(b.id);
                    continue;
                }
                if (!b2Body_IsValid(b.id))
                    continue;
                auto& t = obj->transform();
                if (b.fixed)
                    b2Body_SetTransform(b.id, position(t), b2MakeRot(t.rotation.z * rad));
            }
            if (plane_)
                plane_->step(step);
            for (auto& b : flat_) {
                if (b.fixed || !b2Body_IsValid(b.id))
                    continue;
                if (auto* obj = find(b.index)) {
                    auto& t = obj->transform();
                    auto p = b2Body_GetPosition(b.id);
                    t.position.x = p.x * unit_;
                    t.position.y = p.y * unit_;
                    t.rotation.z = b2Rot_GetAngle(b2Body_GetRotation(b.id)) / rad;
                    auto speed = b2Body_GetLinearVelocity(b.id);
                    auto* rb = obj->template getComponent<RigidBody2D>();
                    rb->vx = speed.x;
                    rb->vy = speed.y;
                }
            }
#endif
#if ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D
            for (auto& b : solids_) {
                if (!b.body)
                    continue;
                auto* obj = find(b.index);
                if (!obj || !obj->template getComponent<RigidBody3D>()) {
                    world_->world().destroyRigidBody(b.body);
                    b.body = nullptr;
                    continue;
                }
                if (b.fixed) {
                    auto& t = obj->transform();
                    b.body->setTransform({vector(t.position), reactphysics3d::Quaternion::fromEulerAngles(
                                                                  vector(t.rotation, rad))});
                }
            }
            if (world_)
                world_->step(step);
            for (auto& b : solids_) {
                if (!b.body || b.fixed)
                    continue;
                if (auto* obj = find(b.index)) {
                    auto& t = obj->transform();
                    auto p = b.body->getTransform();
                    auto a = World::angles(p.getOrientation());
                    t.position = {p.getPosition().x, p.getPosition().y, p.getPosition().z};
                    t.rotation = {a.x / rad, a.y / rad, a.z / rad};
                    auto* rb = obj->template getComponent<RigidBody3D>();
                    auto speed = b.body->getLinearVelocity();
                    rb->vx = speed.x;
                    rb->vy = speed.y;
                    rb->vz = speed.z;
                }
            }
#endif
        }
    }
};
}
