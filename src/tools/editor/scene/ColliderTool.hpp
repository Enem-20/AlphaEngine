#pragma once

#include "Project.hpp"
#include <Alpha/Engine/Authoring/DebugDraw.hpp>
#include <Alpha/Engine/CharacterController3D.hpp>

namespace Editor {
struct ColliderTool {
    using Part = Alpha::Engine::Levels::Component;
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    static constexpr auto controller = "CharacterController3D";
    static constexpr auto dimensions = "ColliderSize";

    static const Part* component(const Object& object, std::string_view type) {
        for (const auto& c : object.components)
            if (c.type == type) return &c;
        return nullptr;
    }
    static bool available(const Object* object) {
        return object && !object->parts.legacyCamera &&
               (object->spatial() ? component(*object, controller) || component(*object, "RigidBody3D")
                                  : component(*object, "RigidBody2D") != nullptr);
    }
    static float get(const Part& part, std::string_view name, float fallback = 0) {
        for (const auto& f : part.fields)
            if (f.name == name && !f.text) return float(f.value);
        return fallback;
    }
    static Vec3 size(const Object& object) {
        if (auto* part = component(object, controller)) {
            const Physics::CharacterController3D defaults;
            float d = 2 * get(*part, "radius", defaults.radius);
            return {d, get(*part, "height", defaults.height), d};
        }
        Vec3 result = object.spatial()      ? object.placement().transform().scale
                      : object.renderable() ? Vec3{float(object.width), float(object.height), 1}
                                            : Vec3{1, 1, 1};
        if (auto* part = component(object, dimensions))
            result =
                Physics::ColliderSize{get(*part, "width"), get(*part, "height"), get(*part, "depth")}.resolve(result);
        return result;
    }
    static void set(Part& entry, const char* name, float value) {
        for (auto& field : entry.fields)
            if (field.name == name) {
                field.value = value;
                field.text.reset();
                return;
            }
        entry.fields.push_back({name, value});
    }
    static bool resize(Object& object, Vec3 initial, int axis, float factor, auto&& before) {
        if (!available(&object) || !std::isfinite(factor)) return false;
        if (factor == 1 && Alpha::Engine::Levels::same(size(object), initial)) return false;
        auto scale = [&](float n) { return std::clamp(n * factor, .01f, 10000.f); };
        Vec3 next{axis == 0 || axis == 1 ? scale(initial.x) : initial.x,
                  axis == 0 || axis == 2 ? scale(initial.y) : initial.y,
                  axis == 0 || axis == 3 ? scale(initial.z) : initial.z};
        bool character = component(object, controller) != nullptr;
        bool sphere =
            object.spatial() ? object.bits("RigidBody3D", "sphere", 0) : object.bits("RigidBody2D", "circle", 0);
        bool capsule = object.spatial() && object.bits("RigidBody3D", "capsule", 0);
        if (character || sphere || capsule) {
            if (!character && sphere) {
                float d = scale(std::min(initial.x, initial.y));
                if (object.spatial()) d = scale(std::min({initial.x, initial.y, initial.z}));
                next = {d, d, d};
            } else {
                float diameter = std::min(initial.x, initial.z);
                if (axis != 2) diameter = scale(diameter);
                if (auto* part = component(object, controller)) {
                    const float skin = get(*part, "skin", Physics::CharacterController3D{}.skin);
                    diameter = std::max(diameter, 2 * skin + .001f);
                }
                next.x = next.z = diameter;
                next.y = std::max(next.y, diameter);
            }
        }
        if (!object.spatial()) next.z = 1;
        if (Alpha::Engine::Levels::same(size(object), next)) return false;
        before();
        const char* type = character ? controller : dimensions;
        auto it = std::ranges::find(object.components, type, &Part::type);
        auto& part = it == object.components.end() ? object.components.emplace_back(type) : *it;
        if (character)
            set(part, "radius", next.x * .5f);
        else {
            set(part, "width", next.x);
            if (object.spatial()) set(part, "depth", next.z);
        }
        set(part, "height", next.y);
        return true;
    }
    // Emit world-space edges shared by the scene tool and the debug overlay.
    static void outline(Transform pose, bool solid, bool round, bool capsule, auto line) {
        const Levels::Basis basis(pose.rotation);
        auto world = [&](Vec3 v) { return basis.shift(pose.position, v.x, v.y, v.z); };
        Vec3 h{pose.scale.x * .5f, pose.scale.y * .5f, solid ? pose.scale.z * .5f : 0};
        if (!round && !capsule) {
            Vec3 corners[8]{};
            for (int i = 0; i < (solid ? 8 : 4); ++i) {
                corners[i] = world({i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z});
                for (int bit : {1, 2, 4})
                    if (i & bit) line(corners[i ^ bit], corners[i]);
            }
            return;
        }
        float r = std::min(h.x, h.y);
        if (solid) r = std::min(r, h.z);
        const bool horizontal = !solid && h.x > h.y;
        const float offset = round ? 0.f : (horizontal ? h.x : h.y) - r;
        auto ring = [&](auto point) {
            auto prev = world(point(r, 0.f));
            for (int k = 1; k <= 24; ++k) {
                float a = k * 15.f * Levels::Basis::rad;
                auto next = world(point(r * std::cos(a), r * std::sin(a)));
                line(prev, next);
                prev = next;
            }
        };
        auto profile = [&](auto point) {
            for (int side : {-1, 1}) {
                Vec3 prev = world(point(r, side * offset));
                for (int k = 1; k <= 12; ++k) {
                    float a = k * 15.f * Levels::Basis::rad;
                    auto next = world(point(r * std::cos(a), side * (offset + r * std::sin(a))));
                    line(prev, next);
                    prev = next;
                }
                if (offset > 0) line(world(point(r * side, offset)), world(point(r * side, -offset)));
            }
        };
        profile([=](float x, float y) { return horizontal ? Vec3{y, x, 0} : Vec3{x, y, 0}; });
        if (solid) {
            profile([](float z, float y) { return Vec3{0, y, z}; });
            ring([=](float x, float z) { return Vec3{x, offset, z}; });
            if (offset > 0) ring([=](float x, float z) { return Vec3{x, -offset, z}; });
        }
    }
    static void draw(GameFrame& frame, auto area, const Object& object, auto project) {
        Draw draw;
        draw.begin(frame, area.x, area.y, area.w, area.h, Draw::Colliders);
        bool solid = object.spatial(), character = component(object, controller) != nullptr;
        auto pose = object.placement().transform();
        if (character) pose.rotation = {};
        pose.scale = size(object);
        bool round =
            !character && (solid ? object.bits("RigidBody3D", "sphere", 0) : object.bits("RigidBody2D", "circle", 0));
        bool capsule = character || object.bits(solid ? "RigidBody3D" : "RigidBody2D", "capsule", 0);
        outline(pose, solid, round, capsule, [&](Vec3 a, Vec3 b) {
            auto p = project(a), q = project(b);
            if (p.visible && q.visible) draw.line({p.x, p.y}, {q.x, q.y}, Draw::color(Draw::Colliders));
        });
    }
};
} // namespace Editor
