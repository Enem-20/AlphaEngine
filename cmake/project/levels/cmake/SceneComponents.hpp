#pragma once

#include <Alpha/Engine/Levels/Components.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Contracts/Reflection.hpp>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#include <string>
#if ALPHA_EDITOR
#include <vector>
#endif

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
#else
#include "DefaultComponents.hpp"
#endif

#if !ALPHA_EDITOR || ALPHA_PLAY_MODULE
#if ALPHA_PROJECT_COMPONENTS
#include <Components.hpp>
#endif
#if __has_include(<ComponentIncludes.hpp>)
#include <ComponentIncludes.hpp>
#endif
#endif

namespace Gameplay::Layout {
using namespace Alpha::Engine;

using Alpha::Engine::Levels::Property;
using Alpha::Engine::Levels::Component;
using Alpha::Engine::Levels::assign;

inline void componentTypes(auto&& visit) {
    visit.template operator()<Camera3D>("Camera3D");
#if ALPHA_PHYSICS_2D
    visit.template operator()<Components::RigidBody2D>("RigidBody2D");
#endif
#if ALPHA_PHYSICS_3D
    visit.template operator()<Components::RigidBody3D>("RigidBody3D");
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
                if constexpr (std::is_arithmetic_v<Field>)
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
    if constexpr (std::is_same_v<T, Camera3D>)
        visit("priority", value.priority);
#if ALPHA_HAS_STATIC_REFLECTION
    else visitProperties(value, visit);
#else
    else if constexpr (std::is_same_v<T, Components::Health>)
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

inline Status configure(const Component& spec, GameObject* object) {
    const char* name = spec.name();
    const bool screen = std::strncmp(name, "UI/", 3) == 0;
    if (screen || std::strncmp(name, "Lua/", 4) == 0) {
#if ALPHA_NO_SCENE_LUA
        return fail("Lua is disabled in game.features.cmake");
#else
        const char* path = name + (screen ? 3 : 4);
        auto length = std::strlen(path);
        if (spec.size() || length <= 4 || *path == '/' || std::strstr(path, "..") ||
            std::strpbrk(path, "\\:") ||
            (std::strcmp(path + length - 4, ".lua") &&
             (!screen || length <= 5 || std::strcmp(path + length - 5, ".json"))))
            return fail("Invalid script or UI path");
        if (object && !screen) {
            auto script = object->addBehaviour("Lua", path);
            if (!script)
                return fail(script.error());
        }
        return {};
#endif
    }
    Status result{};
    bool known = false;
    componentTypes([&]<class T>(const char* type) {
        if (std::strcmp(name, type))
            return;
        known = true;
        T value{};
        unsigned matched = 0;
        properties(value, [&](const char* key, auto& field) {
            for (unsigned i = 0; i < spec.size(); ++i) {
                const auto& entry = spec.fields[i];
                if (!entry.matches(key))
                    continue;
                if (assign(field, entry.value))
                    ++matched;
                break;
            }
        });
        if (matched != spec.size()) {
            result = fail("Invalid or duplicate component field");
            return;
        }
        if (object) {
            if constexpr (std::is_same_v<T, Camera3D>) {
                auto* lens = object->getComponent<Camera3D>();
                if (!lens) result = fail("Camera3D requires a camera object");
                else lens->priority = value.priority;
                return;
            }
            auto added = object->addComponent(value);
            if (!added) {
                result = fail(added.error());
                return;
            }
        }
    });
    if (!known)
        return fail("Unknown scene component");
    return result;
}
}
