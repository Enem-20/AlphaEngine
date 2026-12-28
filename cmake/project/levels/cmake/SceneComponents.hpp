#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Levels/Components.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/RigidBody.hpp>

namespace Gameplay::Components {
#if ALPHA_PHYSICS_2D
using Alpha::Engine::Physics::RigidBody2D;
#endif
#if ALPHA_PHYSICS_3D
using Alpha::Engine::Physics::RigidBody3D;
#endif
}

#if __has_include(<components/SceneComponents.hpp>)
#include <components/SceneComponents.hpp>
#elif __has_include(<components/Spin.hpp>)
#include <components/Spin.hpp>
#include <components/Velocity.hpp>
#else
#include "DefaultComponents.hpp"
#endif

namespace Gameplay::Layout {
using namespace Alpha::Engine;

using Alpha::Engine::Levels::Property;
using Alpha::Engine::Levels::Component;
using Alpha::Engine::Levels::assign;

Status configure(const Component& spec, GameObject* object);
}
