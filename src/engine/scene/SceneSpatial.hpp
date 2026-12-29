#pragma once

#include <Alpha/Engine/Basis.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>

namespace Alpha::Engine {

// Pass to SpatialView::queryIf with the part of the world of interest.
// Plane tests are conservative for both BVH branches and individual boxes.
class CameraFrustum {
    Vec3 eye_, back_, sides_[4]{};
    float depth_{};

  public:
    CameraFrustum(const Transform& camera, Camera3D lens, float aspect, float depth)
        : eye_(camera.position) {
        if (!Camera3D::validFov(lens.verticalFov) || !(aspect > 0)) return;
        const Levels::Basis basis(camera.rotation);
        const float angle = lens.verticalFov * (.5f * Levels::Basis::rad);
        const float vertical = std::sin(angle) / std::cos(angle), horizontal = vertical * aspect;
        back_ = basis.back;
        sides_[0] = basis.shift({}, 1, 0, -horizontal);
        sides_[1] = basis.shift({}, -1, 0, -horizontal);
        sides_[2] = basis.shift({}, 0, 1, -vertical);
        sides_[3] = basis.shift({}, 0, -1, -vertical);
        depth_ = depth;
    }
    bool operator()(const SpatialBounds& bounds) const {
        if (!(depth_ > 0)) return false;
        auto support = [&](Vec3 n) {
            auto extent = [](float d, float lo, float hi, float eye) { return d * ((d < 0 ? lo : hi) - eye); };
            return extent(n.x, bounds.min.x, bounds.max.x, eye_.x) +
                   extent(n.y, bounds.min.y, bounds.max.y, eye_.y) +
                   extent(n.z, bounds.min.z, bounds.max.z, eye_.z);
        };
        const float distance = support({-back_.x, -back_.y, -back_.z});
        const float bias = 1.e-5f * (1 + std::abs(distance));
        if (distance < -bias || support(back_) < -depth_ - bias) return false;
        for (auto side : sides_)
            if (support(side) < -bias) return false;
        return true;
    }
};

// The caller supplies the world-space shape and mobility policy. A snapshot
// never retains a pointer to an object across an unload or a scene change.
struct SceneProxy {
    SpatialBounds bounds;
    unsigned layer{~0u};
    bool dynamic{};
};

template<class Scene, class Runtime>
class SceneSpatial {
    const Scene& scene_;
    Runtime& runtime_;
    SpatialIndex index_;
    unsigned revision_{}, generation_{};
    bool ready_{};

  public:
    SceneSpatial(const Scene& scene, Runtime& runtime, SpatialIndex index)
        : scene_(scene), runtime_(runtime), index_(index) {}

    [[nodiscard]] bool rebuild(auto&& describe, float cellSize = 4) {
        revision_ = scene_.revision();
        ready_ = index_.build(scene_.objectCount(), [&](unsigned i) {
            auto* object = scene_.object(runtime_, i);
            const SceneProxy proxy = object ? describe(i, *object) : SceneProxy{{}, 0};
            return SpatialItem{proxy.bounds, i, proxy.layer, proxy.dynamic};
        }, cellSize);
        generation_ = index_.generation();
        return current();
    }
    bool current() const {
        return ready_ && revision_ == scene_.revision() && generation_ == index_.generation() &&
               index_.size() == scene_.objectCount();
    }
    [[nodiscard]] bool refresh(unsigned i, SpatialBounds bounds, unsigned layer) {
        ready_ = current() && index_.update(i, bounds, layer);
        return ready_;
    }
    // False means stale. Rebuild before reading the new scene.
    [[nodiscard]] bool eachIf(const SpatialBounds& area, auto&& accept, auto&& visit, unsigned mask = ~0u) const {
        if (!current() || !area.valid()) return false;
        index_.queryIf(area, accept, [&](unsigned i) {
            auto* object = scene_.object(runtime_, i);
            if (object && object->active()) visit(i, *object);
            return !current();
        }, mask);
        return current();
    }
    [[nodiscard]] bool each(const SpatialBounds& area, auto&& visit, unsigned mask = ~0u) const {
        return eachIf(area, [](const SpatialBounds&) { return true; }, visit, mask);
    }
};
}
