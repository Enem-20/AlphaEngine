#pragma once

namespace Alpha::Engine::Physics {
struct RigidBody2D {
    bool fixed{}, circle{}, capsule{}, lockRotation{};
    float gravity{1}, density{1}, friction{.3f}, restitution{}, damping{}, vx{}, vy{};
};
struct RigidBody3D {
    bool fixed{}, sphere{}, lockRotation{}, gravity{true};
    float density{1}, friction{.3f}, restitution{}, damping{}, vx{}, vy{}, vz{};
};
}
