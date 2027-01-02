#pragma once

#include "PropertySchema.hpp"
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
#include <Alpha/Engine/SplitScreen.hpp>
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
#include <Alpha/Engine/Levels/Geometry.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <Alpha/Engine/SceneReplication.hpp>
#endif
#include <Alpha/Engine/AudioScene.hpp>
#include <Alpha/Engine/PhysicsComponents.hpp>
#if ALPHA_EDITOR || ALPHA_SCENE_NPCS
#include <Alpha/Engine/NpcComponents.hpp>
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_DYNAMIC_NAVIGATION
#include <Alpha/Engine/NavDynamic.hpp>
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif
#if ALPHA_PHYSICS_3D && (ALPHA_EDITOR || ALPHA_SCENE_VEHICLES || ALPHA_SCENE_RAGDOLLS || ALPHA_SCENE_FRACTURES)
#include <Alpha/Engine/PhysicsEffects.hpp>
#endif
#include <Alpha/Engine/CharacterController3D.hpp>
#if ALPHA_SCENE_CAMERA_RIG || ALPHA_EDITOR
#include <Alpha/Engine/CameraRig3D.hpp>
#endif
#if ALPHA_SCENE_CHARACTER_LOCOMOTION || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
#include <Alpha/Engine/CharacterLocomotion.hpp>
#endif
#if ALPHA_SCENE_CHARACTER_MOTOR || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
#include <Alpha/Engine/CharacterMotor.hpp>
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_MOTION_LINK
#include <Alpha/Engine/AnimationMotionLink.hpp>
#endif
#include <Alpha/Engine/MeshLod.hpp>
#include <Alpha/Engine/RenderQuality.hpp>
#include <Alpha/Engine/LightingFields.hpp>
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SkinnedMeshRenderer.hpp>
#if ALPHA_EDITOR || ALPHA_SCENE_CHARACTER_LOD
#include <Alpha/Engine/CharacterLod.hpp>
#endif
#include <string>
#include <type_traits>

#if ALPHA_PROJECT_COMPONENTS
#include <Components.hpp>
#endif
#if __has_include(<ComponentIncludes.hpp>)
#include <ComponentIncludes.hpp>
#endif

namespace Gameplay::Layout {
inline void componentTypes(auto&& visit) {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
    visit.template operator()<NetworkIdentity>("NetworkIdentity");
    visit.template operator()<NetworkTransform>("NetworkTransform");
    visit.template operator()<NetworkAnimator>("NetworkAnimator");
    visit.template operator()<NetworkPrefab>("NetworkPrefab");
    visit.template operator()<NetworkPrediction>("NetworkPrediction");
    visit.template operator()<NetworkSession>("NetworkSession");
#endif
    visit.template operator()<Camera3D>("Camera3D");
#if ALPHA_SCENE_CAMERA_RIG || ALPHA_EDITOR
    visit.template operator()<Alpha::Engine::CameraRig3D>("CameraRig3D");
#endif
#if ALPHA_SCENE_CAMERA_SHOTS || ALPHA_EDITOR
    visit.template operator()<Alpha::Engine::CameraShot3D>("CameraShot3D");
#endif
#if ALPHA_SCENE_CAMERA_ZONES || ALPHA_EDITOR
    visit.template operator()<Alpha::Engine::CameraZone3D>("CameraZone3D");
#endif
#if ALPHA_SCENE_CHARACTER_LOCOMOTION || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
    visit.template operator()<Alpha::Engine::Physics::CharacterLocomotion>("CharacterLocomotion");
#endif
#if ALPHA_SCENE_CHARACTER_MOTOR || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
    visit.template operator()<Alpha::Engine::Physics::CharacterMotor>("CharacterMotor");
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_MOTION_LINK
    visit.template operator()<Alpha::Engine::Animation::MotionLink>("MotionLink");
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_NPCS
    visit.template operator()<Alpha::Engine::AI::Npc>("Npc");
    visit.template operator()<Alpha::Engine::AI::Patrol>("Patrol");
    visit.template operator()<Alpha::Engine::AI::NpcTarget>("NpcTarget");
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_DYNAMIC_NAVIGATION
    visit.template operator()<Alpha::Engine::Physics::NavLink>("NavLink");
    visit.template operator()<Alpha::Engine::Physics::NavObstacle>("NavObstacle");
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_ADAPTIVE_UPDATE
    visit.template operator()<Alpha::Engine::AdaptiveUpdate>("AdaptiveUpdate");
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_CHARACTER_LOD
    visit.template operator()<Alpha::Engine::CharacterLod>("CharacterLod");
#endif
#if ALPHA_PHYSICS_3D && (ALPHA_EDITOR || ALPHA_SCENE_VEHICLES)
    visit.template operator()<Alpha::Engine::Physics::Vehicle3D>("Vehicle3D");
    visit.template operator()<Alpha::Engine::Physics::VehicleWheel3D>("VehicleWheel3D");
#endif
#if ALPHA_PHYSICS_3D && (ALPHA_EDITOR || ALPHA_SCENE_RAGDOLLS)
    visit.template operator()<Alpha::Engine::Physics::Ragdoll3D>("Ragdoll3D");
    visit.template operator()<Alpha::Engine::Physics::RagdollBone3D>("RagdollBone3D");
#endif
#if ALPHA_PHYSICS_3D && (ALPHA_EDITOR || ALPHA_SCENE_FRACTURES)
    visit.template operator()<Alpha::Engine::Physics::Destructible3D>("Destructible3D");
    visit.template operator()<Alpha::Engine::Physics::FracturePiece3D>("FracturePiece3D");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_AUDIO
    visit.template operator()<Alpha::Engine::AudioSource>("AudioSource");
    visit.template operator()<Alpha::Engine::AudioListener>("AudioListener");
    visit.template operator()<Alpha::Engine::AudioWall>("AudioWall");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
    visit.template operator()<Alpha::Engine::Physics::ContinuousCollision>("ContinuousCollision");
#endif
#if ALPHA_PHYSICS_2D
    visit.template operator()<Alpha::Engine::Physics::Joint2D>("Joint2D");
#endif
#if ALPHA_PHYSICS_3D
    visit.template operator()<Alpha::Engine::Physics::MeshCollider3D>("MeshCollider3D");
    visit.template operator()<Alpha::Engine::Physics::ConvexCollider3D>("ConvexCollider3D");
    visit.template operator()<Alpha::Engine::Physics::Joint3D>("Joint3D");
#endif
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_QUALITY
    visit.template operator()<Alpha::Engine::RenderQuality>("RenderQuality");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
    visit.template operator()<Alpha::Engine::Light3D>("Light3D");
    visit.template operator()<Alpha::Engine::Surface3D>("Surface3D");
    visit.template operator()<Alpha::Engine::ReflectionProbe3D>("ReflectionProbe3D");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_ANIMATION
    visit.template operator()<Alpha::Engine::Animator>("Animator");
    visit.template operator()<Alpha::Engine::SkinnedMeshRenderer>("SkinnedMeshRenderer");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_LOD
    visit.template operator()<MeshLod>("MeshLod");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
    visit.template operator()<CameraView>("CameraView");
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
    visit.template operator()<Alpha::Engine::SplitScreen>("SplitScreen");
#endif
    visit.template operator()<RenderMask>("RenderMask");
    visit.template operator()<RenderLayer>("RenderLayer");
    visit.template operator()<RenderTexture>("RenderTexture");
#endif
#if ALPHA_PHYSICS_2D
    visit.template operator()<Components::RigidBody2D>("RigidBody2D");
#endif
#if ALPHA_PHYSICS_3D
    visit.template operator()<Components::RigidBody3D>("RigidBody3D");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_3D
    visit.template operator()<Alpha::Engine::Physics::CharacterController3D>("CharacterController3D");
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_COLLIDER_SIZE
    visit.template operator()<Alpha::Engine::Physics::ColliderSize>("ColliderSize");
#endif
#if ALPHA_HAS_STATIC_REFLECTION
    using namespace std::meta;
    static constexpr auto types =
        std::define_static_array(members_of(^^Gameplay::Components, access_context::unprivileged()));
    template for (constexpr auto type : types) {
        if constexpr (is_type(type) && is_class_type(type) && has_identifier(type)) {
            using T = [:type:];
            if constexpr (
#if ALPHA_PS1 && !ALPHA_SCENE_EXITS
                          !std::is_same_v<T, Components::SceneExit> &&
#endif
                          !std::is_same_v<T, Alpha::Engine::Physics::RigidBody2D> &&
                          !std::is_same_v<T, Alpha::Engine::Physics::RigidBody3D>)
                visit.template operator()<T>(std::define_static_string(identifier_of(type)));
        }
    }
#else
    visit.template operator()<Components::Health>("Health");
    visit.template operator()<Components::PlayerInput>("PlayerInput");
#if !ALPHA_PS1 || ALPHA_SCENE_EXITS
    visit.template operator()<Components::SceneExit>("SceneExit");
#endif
    visit.template operator()<Components::Velocity>("Velocity");
    visit.template operator()<Components::Spin>("Spin");
#endif
}

#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
template<class T> consteval bool networkComponent() {
    if constexpr (std::same_as<T, Physics::RigidBody2D> || std::same_as<T, Physics::RigidBody3D>) return true;
#if ALPHA_HAS_STATIC_REFLECTION
    return std::meta::parent_of(std::meta::dealias(^^T)) == ^^Gameplay::Components;
#else
    return std::same_as<T, Components::Health> || std::same_as<T, Components::PlayerInput> ||
           std::same_as<T, Components::SceneExit> || std::same_as<T, Components::Velocity> ||
           std::same_as<T, Components::Spin>;
#endif
}

template<class T> constexpr void networkMembers(auto visit) {
#if ALPHA_HAS_STATIC_REFLECTION
    Net::visitNetworkFields<T>(visit);
#else
    if constexpr (requires { T::networkFields(visit); }) T::networkFields(visit);
    else if constexpr (std::same_as<T, Components::Health>) visit.template operator()<&T::hp>("hp");
    else if constexpr (std::same_as<T, Components::PlayerInput>) visit.template operator()<&T::player>("player");
    else if constexpr (std::same_as<T, Components::SceneExit>) visit.template operator()<&T::enabled>("enabled");
    else if constexpr (std::same_as<T, Components::Velocity> || std::same_as<T, Components::Spin>) {
        visit.template operator()<&T::x>("x");
        visit.template operator()<&T::y>("y");
        visit.template operator()<&T::z>("z");
    } else if constexpr (std::same_as<T, Physics::RigidBody2D> || std::same_as<T, Physics::RigidBody3D>) {
        visit.template operator()<&T::fixed>("fixed");
        if constexpr (std::same_as<T, Physics::RigidBody2D>) visit.template operator()<&T::circle>("circle");
        else visit.template operator()<&T::sphere>("sphere");
        visit.template operator()<&T::capsule>("capsule");
        visit.template operator()<&T::lockRotation>("lockRotation");
        visit.template operator()<&T::gravity>("gravity");
        visit.template operator()<&T::density>("density");
        visit.template operator()<&T::friction>("friction");
        visit.template operator()<&T::restitution>("restitution");
        visit.template operator()<&T::damping>("damping");
        visit.template operator()<&T::vx>("vx");
        visit.template operator()<&T::vy>("vy");
        if constexpr (std::same_as<T, Physics::RigidBody3D>) visit.template operator()<&T::vz>("vz");
    }
#endif
}

template<class T> constexpr void replicatedFields(auto visit) {
    if constexpr (networkComponent<T>())
        networkMembers<T>([&]<auto...>(std::string_view name) { visit(name); });
}

inline Status bindReplication(Net::SceneReplication& plan, GameObject& object, unsigned sourceId, unsigned parentId = 0) {
    return plan.add(object, sourceId, [](auto& fields) {
        // Scene construction creates visual components from placements. They
        // are local prefab defaults and never come from a network payload.
        fields.template local<Rectangle>();
        fields.template local<MeshRenderer>();
        fields.template local<MeshTint>();
        fields.template local<Levels::Primitive3D>();
        fields.template local<Levels::PrimitiveMaterial>();
        fields.template local<Material>();
        componentTypes([&]<class T>(const char* name) {
            if constexpr (networkComponent<T>())
                fields.template component<T>(name, [](auto visit) { networkMembers<T>(visit); });
            else
                fields.template local<T>();
        });
    }, parentId);
}
#endif

#if ALPHA_HAS_STATIC_REFLECTION
template <std::meta::info... Members> consteval const char* propertyName() {
    std::string path;
    auto append = [&](std::meta::info m) consteval {
        if (!path.empty())
            path += '.';
        path += std::meta::identifier_of(m);
    };
    (append(Members), ...);
    return std::define_static_string(path);
}
template <std::meta::info... Path, class T> void visitProperties(T& value, auto& visit) {
    using namespace std::meta;
    static constexpr auto members =
        std::define_static_array(nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto member : members) {
        if constexpr (has_identifier(member) && !is_bit_field(member)) {
            using Field = [:type_of(member):];
            if constexpr (!std::is_const_v<Field> && !std::is_volatile_v<Field>) {
                if constexpr (std::is_arithmetic_v<Field> || std::is_enum_v<Field> || textProperty<Field> ||
                              Alpha::Engine::SceneReference<Field>)
                    visit(propertyName<Path..., member>(), value.[:member:]);
                else if constexpr (std::is_class_v<Field>) {
                    if constexpr (parent_of(dealias(^^Field)) == ^^Gameplay::Components ||
                                  parent_of(dealias(^^Field)) == ^^T ||
                                  std::is_same_v<Field, Alpha::Engine::Physics::RigidBody2D> ||
                                  std::is_same_v<Field, Alpha::Engine::Physics::RigidBody3D>)
                        visitProperties<Path..., member>(value.[:member:], visit);
                }
            }
        }
    }
}
#endif

template <class T> void properties(T& value, auto&& visit) {
    if constexpr (requires { Alpha::Engine::lightFields(value,visit); }) {
        Alpha::Engine::lightFields(value,visit);
    } else if constexpr (requires { Alpha::Engine::audioFields(value,visit); }) {
        Alpha::Engine::audioFields(value,visit);
    } else if constexpr (requires { T::editorFields(value,visit); }) {
        T::editorFields(value,visit);
    } else if constexpr (std::is_same_v<T, Alpha::Engine::RenderQuality>) {
        visit("perPixel", value.perPixel);
        visit("bloom", value.bloom);
        visit("ssao", value.ssao);
        visit("toneMap", value.toneMap);
        visit("occlusion", value.occlusion);
        visit("autoLod", value.autoLod);
        visit("batchInstances", value.batchInstances);
        visit("shadowSize", value.shadowSize);
        visit("cascades", value.cascades);
        visit("exposure", value.exposure);
        visit("bloomThreshold", value.bloomThreshold);
        visit("bloomStrength", value.bloomStrength);
        visit("aoStrength", value.aoStrength);
        visit("lodDistance", value.lodDistance);
        visit("priority", value.priority);
        visit("environment", value.environment);
#if !ALPHA_PS1
        visit("aoRadius", value.aoRadius);
        visit("aoBias", value.aoBias);
        visit("screenReflections", value.screenReflections);
        visit("reflectionDistance", value.reflectionDistance);
        visit("volumeDensity", value.volumeDensity);
        visit("volumeAnisotropy", value.volumeAnisotropy);
        visit("volumeDistance", value.volumeDistance);
        visit("contrast", value.contrast);
        visit("saturation", value.saturation);
        visit("vignette", value.vignette);
#else
        // Shared scene files can include desktop effects without reserving
        // per-object storage for them on the fixed renderer.
        float ignored{};
        for (auto name : {"aoRadius","aoBias","screenReflections","reflectionDistance","volumeDensity",
                          "volumeAnisotropy","volumeDistance","contrast","saturation","vignette"})
            visit(name, ignored);
#endif
    } else if constexpr (std::is_same_v<T, Camera3D>) {
        visit("priority", value.priority);
        visit("verticalFov", value.verticalFov);
    } else if constexpr (std::is_same_v<T, Alpha::Engine::Physics::ColliderSize>) {
        visit("width", value.width);
        visit("height", value.height);
        visit("depth", value.depth);
    } else if constexpr (std::is_same_v<T, Alpha::Engine::Physics::CharacterController3D>) {
        visit("radius", value.radius);
        visit("height", value.height);
        visit("slopeLimit", value.slopeLimit);
        visit("stepHeight", value.stepHeight);
        visit("snapDistance", value.snapDistance);
        visit("skin", value.skin);
    } else if constexpr (std::is_same_v<T, MeshLod>) {
        visit("medium", value.medium);
        visit("mediumDistance", value.mediumDistance);
        visit("distant", value.distant);
        visit("distantDistance", value.distantDistance);
        visit("radius", value.radius);
    } else if constexpr (std::is_same_v<T, CameraView>) {
        visit("channel", value.channel);
        visit("mask", value.mask);
    } else if constexpr (std::is_same_v<T, RenderMask>) {
        visit("bits", value.bits);
    } else if constexpr (std::is_same_v<T, RenderLayer>) {
        visit("name", value.name);
        visit("visible", value.visible);
    } else if constexpr (std::is_same_v<T, RenderTexture>) {
        visit("target", value.target);
    }
#if ALPHA_HAS_STATIC_REFLECTION
    else visitProperties(value, visit);
#else
    else if constexpr (std::is_same_v<T, Alpha::Engine::Animator>) {
        visit("rig", value.rig);
        visit("group", value.group);
        visit("clip", value.clip);
        visit("tree", value.tree);
        visit("playing", value.playing);
        visit("speed", value.speed);
        visit("input0", value.input0);
        visit("input1", value.input1);
        visit("input2", value.input2);
        visit("input3", value.input3);
    } else if constexpr (std::is_same_v<T, Alpha::Engine::SkinnedMeshRenderer>) {
        visit("group", value.group);
        visit("part", value.part);
        visit("material", value.material);
        visit("visible", value.visible);
    } else if constexpr (std::is_same_v<T, Components::Health>)
        visit("hp", value.hp);
    else if constexpr (std::is_same_v<T, Components::SceneExit>)
        visit("enabled", value.enabled);
    else if constexpr (std::is_same_v<T, Components::PlayerInput>)
        visit("player", value.player);
    else if constexpr (std::is_same_v<T, Alpha::Engine::Physics::RigidBody2D> ||
                       std::is_same_v<T, Alpha::Engine::Physics::RigidBody3D>) {
        visit("fixed", value.fixed);
        if constexpr (std::is_same_v<T, Alpha::Engine::Physics::RigidBody2D>) {
            visit("circle", value.circle);
            visit("capsule", value.capsule);
        } else {
            visit("sphere", value.sphere);
            visit("capsule", value.capsule);
            visit("vz", value.vz);
        }
        visit("lockRotation", value.lockRotation);
        visit("gravity", value.gravity);
        visit("density", value.density);
        visit("friction", value.friction);
        visit("restitution", value.restitution);
        visit("damping", value.damping);
        visit("vx", value.vx);
        visit("vy", value.vy);
    } else if constexpr (std::is_same_v<T, Components::Velocity> || std::is_same_v<T, Components::Spin>) {
        visit("x", value.x);
        visit("y", value.y);
        visit("z", value.z);
    }
#endif
}

}
