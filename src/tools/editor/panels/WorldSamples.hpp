#pragma once

#include <Alpha/Engine/CharacterController3D.hpp>
#include <Alpha/Engine/FrameCapture.hpp>
#include <Alpha/Engine/MeshLod.hpp>
#include <Alpha/Engine/PhysicsComponents.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace Editor {
class WorldSamples {
    using Trace = Alpha::Engine::WorldProfile;
    using Vec3 = Alpha::Engine::Vec3;
    static constexpr unsigned maxObjects = 16384, maxRegions = 32768;

public:
    struct Item {
        std::uint64_t id{};
        std::string name;
        Vec3 position{}, extent{};
        const char* collider{};
        double micros{};
        unsigned triangles{};
        int lod{-1};
    };
    Trace::Resources usage{};
    std::vector<Trace::Region> regions;
    std::vector<Item> items;
    bool flat{}, dropped{};

private:
    std::mutex lock_;
    std::unordered_map<std::uint64_t, Trace::Cost> costs_;
    Trace trace_{this,
        [](void* data, const auto& resources) {
            // Several fixed steps can run before one presentation. Display
            // the last complete set of regions for the presented frame.
            auto& self = *static_cast<WorldSamples*>(data);
            self.usage = resources;
            self.regions.clear();
        },
        [](void* data, const auto& region) {
            auto& self = *static_cast<WorldSamples*>(data);
            if (self.regions.size() < maxRegions) self.regions.push_back(region);
            else self.dropped = true;
        },
        [](void* data, const auto& cost) { static_cast<WorldSamples*>(data)->charge(cost); }};
    Alpha::Engine::FrameCapture probe_{trace_};

    void charge(const Trace::Cost& cost) {
        std::lock_guard guard(lock_);
        auto found = costs_.find(cost.id);
        if (found == costs_.end()) {
            if (costs_.size() == maxObjects) {
                dropped = true;
                return;
            }
            found = costs_.try_emplace(cost.id).first;
        }
        auto& sum = found->second;
        sum.micros += cost.micros;
        sum.triangles += cost.triangles;
        sum.lod = std::max(sum.lod, cost.lod);
    }
    // The map shows the projected footprint of a collider, never a mesh readback.
    static void shape(const Alpha::Engine::GameObject& obj, Item& sample) {
        using namespace Alpha::Engine;
        using namespace Alpha::Engine::Physics;
        const auto scale = obj.transform().scale;
        if (auto* body = obj.getComponent<RigidBody2D>()) {
            auto* r = obj.getComponent<Alpha::Engine::Rectangle>();
            auto size = ColliderSize::forObject(obj, {r ? r->width : 1.f, r ? r->height : 1.f, 1.f});
            sample.extent = {size.x * scale.x, size.y * scale.y, 0};
            sample.collider = body->circle ? "Circle" : body->capsule ? "Capsule" : "Box 2D";
        } else if (auto* controller = obj.getComponent<CharacterController3D>()) {
            sample.collider = "Controller";
            sample.extent = {2 * controller->radius, controller->height, 2 * controller->radius};
        } else if (obj.getComponent<MeshCollider3D>() || obj.getComponent<ConvexCollider3D>()) {
            sample.collider = obj.getComponent<MeshCollider3D>() ? "Mesh" : "Hull";
            if (auto* lod = obj.getComponent<MeshLod>()) {
                const float size = 2 * lod->radius;
                sample.extent = {size * scale.x, size * scale.y, size * scale.z};
            }
        } else if (auto* body = obj.getComponent<RigidBody3D>()) {
            sample.extent = ColliderSize::forObject(obj, scale);
            sample.collider = body->sphere ? "Sphere" : body->capsule ? "Capsule" : "Box 3D";
        }
    }

public:
    [[nodiscard]] auto attach(Alpha::Engine::GameFrame& frame) {
        clear();
        return probe_.attach(frame);
    }
    void clear() {
        usage = {};
        dropped = false;
        costs_.clear();
        items.clear();
        regions.clear();
    }
    void finish(Alpha::Engine::Runtime& runtime, auto&& editorObject) {
        using namespace Alpha::Engine;
        flat = usage.total ? usage.flat : true;
        runtime.each<GameObject>([&](const GameObject& obj) {
            if (!obj.active() || editorObject(obj.id())) return;
            if (!usage.total && obj.getComponent<Camera3D>()) flat = false;
            const auto p = obj.transform().position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
            if (items.size() >= maxObjects) {
                dropped = true;
                return;
            }
            Item item;
            item.id = obj.id();
            item.position = p;
            shape(obj, item);
            if (auto found = costs_.find(item.id); found != costs_.end()) {
                item.micros = found->second.micros;
                item.triangles = found->second.triangles;
                item.lod = found->second.lod;
            } else if (!item.collider) return;
            item.name = obj.name();
            items.push_back(std::move(item));
        });
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.micros != b.micros) return a.micros > b.micros;
            if (a.triangles != b.triangles) return a.triangles > b.triangles;
            return a.id < b.id;
        });
    }
};
}
