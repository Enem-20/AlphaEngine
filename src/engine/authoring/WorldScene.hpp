#pragma once

#include <Alpha/Engine/Authoring/WorldBuilder.hpp>
#include <unordered_set>

namespace Alpha::Engine::Authoring {
// Turn the public scene document into a geometry snapshot. Authoring IDs, not
// runtime object handles or names, are the identity used by streaming.
struct WorldScene {
    static WorldSource capture(const auto& scene, bool flat) {
        WorldSource result{scene.name, flat, scene.canvasWidth, scene.canvasHeight};
        std::unordered_set<unsigned> excluded, retainedParents;
        for (const auto& object : scene.objects) {
            if (object.spatial() == flat) {
                excluded.insert(unsigned(object.id));
                if (object.parent) retainedParents.insert(unsigned(object.parent));
                continue;
            }
            auto has = [&](const char* name) {
                return std::ranges::any_of(object.components, [&](const auto& part) { return part.type == name; });
            };
            const auto body = flat ? "RigidBody2D" : "RigidBody3D";
            const bool rigid = has(body);
            const bool fixed = rigid && object.bits(body, "fixed", 0);
            const bool focus = has("PlayerInput") || has("CharacterController3D") || has("CharacterMotor") || object.hasCamera();
            auto prefix = [&](const char* name) {
                return std::ranges::any_of(object.components, [&](const auto& part) { return part.type.starts_with(name); });
            };
            const bool scripted = prefix("Lua/");
            const bool persistent = prefix("UI/") || focus || (rigid && !fixed);
            auto pose = object.placement().transform();
            if (flat) {
                pose = {{pose.position.x, 0, pose.position.y},
                        {0, -pose.rotation.z, 0},
                        {float(std::max(1, object.width)), 1, float(std::max(1, object.height))}};
            }
            Physics::ColliderSize size;
            for (const auto& part : object.components)
                if (part.type == "ColliderSize")
                    for (const auto& field : part.fields) {
                        if (field.name == "width") size.width = float(field.value);
                        if (field.name == "height") size.height = float(field.value);
                        if (field.name == "depth") size.depth = float(field.value);
                    }
            if (flat) {
                size.depth = size.height;
                size.height = 0;
            }
            if (rigid) pose.scale = size.resolve(pose.scale);
            const bool round = object.bits(body, flat ? "circle" : "sphere", 0);
            const bool capsule = object.bits(body, "capsule", 0);
            auto role = WalkRole::Ignore;
            // Bake the unobstructed floor beneath a movable barrier. Runtime
            // carving and link switches own the changing part of the graph.
            const bool dynamic = !flat && (has("NavObstacle") || has("NavLink"));
            if (!dynamic && !persistent && !scripted && (fixed || (!flat && object.renderable()))) {
                const auto& d = pose.scale;
                const bool floor = !flat && !round && !capsule && d.x >= 2 * d.y && d.z >= 2 * d.y &&
                                   std::abs(Levels::Basis(pose.rotation).up.y) > .5f;
                role = floor ? WalkRole::Floor : WalkRole::Wall;
            }
            result.objects.push_back({unsigned(object.id), unsigned(object.parent), object.name, pose, role, fixed,
                                      persistent, focus, round, capsule, {}, scripted});
        }
        // A cross-space parent cannot be made inactive with only one layer loaded.
        for (auto& object : result.objects) {
            if (excluded.contains(object.parent)) {
                object.parent = 0;
                object.persistent = true;
            }
            if (retainedParents.contains(object.id)) object.persistent = true;
        }
        return result;
    }
};
} // namespace Alpha::Engine::Authoring
