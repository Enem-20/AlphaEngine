#pragma once

#include <reactphysics3d/reactphysics3d.h>
#include <algorithm>
#include <cmath>

namespace Alpha::Engine::Physics {
class World3D {
    using V = reactphysics3d::Vector3;
    using Q = reactphysics3d::Quaternion;
    reactphysics3d::PhysicsCommon common_;
    reactphysics3d::PhysicsWorld* world_;

  public:
    explicit World3D(float gravity = -9.81f) {
        reactphysics3d::PhysicsWorld::WorldSettings settings;
        settings.gravity = {0, gravity, 0};
        world_ = common_.createPhysicsWorld(settings);
    }
    World3D(const World3D&) = delete;
    World3D& operator=(const World3D&) = delete;
    ~World3D() { if (world_) common_.destroyPhysicsWorld(world_); }
    auto& world() { return *world_; }
    reactphysics3d::RigidBody* create(V p, V angles, V size, reactphysics3d::BodyType type,
                                      bool sphere = false, float density = 1, float friction = .3f,
                                      float bounce = 0, bool gravity = true, bool lock = false,
                                      float damping = 0, bool capsule = false) {
        if (!world_) return nullptr;
        auto* body = world_->createRigidBody({p, Q::fromEulerAngles(angles)});
        if (!body) return nullptr;
        V extent{std::max(.005f, size.x / 2), std::max(.005f, size.y / 2), std::max(.005f, size.z / 2)};
        reactphysics3d::CollisionShape* shape;
        const float radius = std::min({extent.x, extent.y, extent.z});
        if (capsule && extent.y <= radius) sphere = true;
        if (sphere)
            shape = common_.createSphereShape(radius);
        else if (capsule)
            shape = common_.createCapsuleShape(radius, 2 * (extent.y - radius));
        else
            shape = common_.createBoxShape(extent);
        if (!shape) {
            world_->destroyRigidBody(body);
            return nullptr;
        }
        auto* collider = body->addCollider(shape, reactphysics3d::Transform::identity());
        if (!collider) {
            world_->destroyRigidBody(body);
            if (sphere) common_.destroySphereShape(static_cast<reactphysics3d::SphereShape*>(shape));
            else if (capsule) common_.destroyCapsuleShape(static_cast<reactphysics3d::CapsuleShape*>(shape));
            else common_.destroyBoxShape(static_cast<reactphysics3d::BoxShape*>(shape));
            return nullptr;
        }
        auto& surface = collider->getMaterial();
        surface.setMassDensity(std::clamp(density, .001f, 1e5f));
        surface.setBounciness(std::clamp(bounce, 0.f, 1.f));
        surface.setFrictionCoefficient(std::clamp(friction, 0.f, 10.f));
        body->updateMassPropertiesFromColliders();
        body->setType(type);
        body->enableGravity(gravity);
        body->setLinearDamping(std::max(0.f, damping));
        if (lock)
            body->setAngularLockAxisFactor({0, 0, 0});
        return body;
    }
    static V angles(const Q& q) {
        return {std::atan2(2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)),
                std::asin(std::clamp(2 * (q.w * q.y - q.x * q.z), -1.f, 1.f)),
                std::atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z))};
    }
    void step(float dt) { world_->update(dt); }
};
}
