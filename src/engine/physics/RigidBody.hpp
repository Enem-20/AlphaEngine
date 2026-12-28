#pragma once
#include <Alpha/Contracts/Transform.hpp>
#include <cmath>

namespace Alpha::Engine::Physics {
// Optional dimensions override in physics space. Zero inherits a dimension from the renderer/pose.
struct ColliderSize {
    static constexpr auto type = "Alpha.ColliderSize.v1";
    float width{}, height{}, depth{};
    Vec3 resolve(Vec3 size) const {
        return {width > 0 ? width : size.x, height > 0 ? height : size.y, depth > 0 ? depth : size.z};
    }
    bool valid() const {
        return width >= 0 && height >= 0 && depth >= 0 &&
               std::isfinite(width) && std::isfinite(height) && std::isfinite(depth);
    }
    static Vec3 forObject(const auto& item, Vec3 size) {
        if (auto* shape = item.template getComponent<ColliderSize>()) return shape->resolve(size);
        return size;
    }
};
struct RigidBody2D {
    bool fixed{}, circle{}, capsule{}, lockRotation{};
    float gravity{1}, density{1}, friction{.3f}, restitution{}, damping{}, vx{}, vy{};
};
struct RigidBody3D {
    bool fixed{}, sphere{}, lockRotation{}, gravity{true};
    float density{1}, friction{.3f}, restitution{}, damping{}, vx{}, vy{}, vz{};
    bool capsule{};
};
}
