#pragma once

#include <Alpha/Engine/SceneSpatial.hpp>
#include <Alpha/Engine/SceneSelection.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <cmath>
#include <optional>

namespace Alpha::Engine {

// Share one set of camera planes across all three simulation stages.
class AdaptiveView {
    Vec3 eye_, rotation_;
    float fov_, aspect_;
    unsigned mask_;
    bool valid_, aligned_;
    CameraFrustum frustum_;
    float vertical_{}, horizontal_{};

  public:
    AdaptiveView(const Transform& camera, Camera3D lens, float aspect, unsigned mask = ~0u)
        : eye_(camera.position), rotation_(camera.rotation), fov_(lens.verticalFov), aspect_(aspect), mask_(mask),
          valid_(Camera3D::validFov(lens.verticalFov) && aspect > 0 && std::isfinite(aspect) &&
                 std::isfinite(rotation_.x + rotation_.y + rotation_.z)),
          aligned_(!rotation_.x && !rotation_.y && !rotation_.z),
          frustum_({{}, rotation_}, lens, aligned_ ? 0 : aspect, 1.e30f) {
        if (valid_ && aligned_) {
            const float angle = fov_ * (.5f * Levels::Basis::rad);
            vertical_ = std::sin(angle) / std::cos(angle);
            horizontal_ = vertical_ * aspect;
        }
    }

    bool matches(const Transform& camera, Camera3D lens, float aspect, unsigned mask) const {
        return rotation_.x == camera.rotation.x && rotation_.y == camera.rotation.y && rotation_.z == camera.rotation.z &&
               fov_ == lens.verticalFov && aspect_ == aspect && mask_ == mask;
    }
    void moveTo(Vec3 position) { eye_ = position; }
    bool valid() const { return valid_; }
    float distanceSquared(Vec3 p) const {
        const auto x = p.x - eye_.x, y = p.y - eye_.y, z = p.z - eye_.z;
        return x*x + y*y + z*z;
    }
    bool visible(Vec3 p, float radius, unsigned layers) const {
        if (!(mask_ & layers)) return false;
        // Planes are camera-relative, so translation never rebuilds them.
        // Axis-aligned planes reduce to a pair of scalar extents on PS1.
        if (aligned_) {
            const float reach = eye_.z - p.z + radius;
            const float bias = 1.e-5f * (1 + std::abs(reach));
            return reach >= -bias && std::abs(p.x - eye_.x) <= radius + horizontal_ * reach + bias &&
                   std::abs(p.y - eye_.y) <= radius + vertical_ * reach + bias;
        }
        return frustum_(SpatialBounds::around({p.x - eye_.x, p.y - eye_.y, p.z - eye_.z}, {radius, radius, radius}));
    }
};

struct AdaptiveUpdate {
    static constexpr auto type = "Alpha.AdaptiveUpdate.v1";
    float nearDistance{8}, farDistance{24}, radius{1.5f};
    unsigned farInterval{2}, hiddenInterval{6};
    bool enabled{true}, npc{true}, animation{true}, physics{true};

    // Runtime state. A fresh component and a scene without a camera always
    // run the full update. A skipped simulation tick forces a fresh sample.
    unsigned frame{}, interval{1};
    bool visible{true}, due{true};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("enabled", v.enabled);
        visit("nearDistance", v.nearDistance);
        visit("farDistance", v.farDistance);
        visit("radius", v.radius);
        visit("farInterval", v.farInterval);
        visit("hiddenInterval", v.hiddenInterval);
        visit("npc", v.npc);
        visit("animation", v.animation);
        visit("physics", v.physics);
    }
    bool valid() const {
        return nearDistance >= 0 && farDistance >= nearDistance && radius >= 0 &&
               std::isfinite(nearDistance + farDistance + radius) && farInterval && hiddenInterval;
    }

    void schedule(const AdaptiveView* view, Vec3 position, unsigned id, unsigned tick, unsigned layers = 1) {
        unsigned stride = 1;
        bool seen = true;
        if (enabled && view && view->valid() && valid()) {
            const auto distance = view->distanceSquared(position);
            if (distance > nearDistance * nearDistance && std::isfinite(distance)) {
                seen = view->visible(position, radius, layers);
                if (!seen) stride = hiddenInterval;
                else if (distance >= farDistance * farDistance) stride = farInterval;
            }
        }
        due = stride == 1 || stride != interval || visible != seen || tick != frame + 1 ||
              (tick + id) % stride == 0;
        interval = stride;
        visible = seen;
        frame = tick;
    }

    template<bool AdaptiveUpdate::*Stage>
    static const AdaptiveUpdate* deferred(auto& object) {
        if constexpr (requires { static_cast<const AdaptiveUpdate*>(object.template getComponent<AdaptiveUpdate>()); }) {
            const auto* policy = object.template getComponent<AdaptiveUpdate>();
            if (policy && policy->enabled && policy->*Stage && !policy->due) return policy;
        }
        return nullptr;
    }
};

class AdaptiveUpdateSystem {
    SceneSelection<GameLimits::dynamic ? 0 : GameLimits::objects, ComponentMatch::All, AdaptiveUpdate> selection_;
    std::optional<AdaptiveView> view_;
    unsigned frame_{};

  public:
    [[nodiscard]] Status update(auto& runtime, auto& scenes, float dt) {
        if (!(dt >= 0 && std::isfinite(dt))) return fail("Invalid adaptive update time step");
        if (!dt || !runtime.template mayHaveComponent<AdaptiveUpdate>()) return {};
        ++frame_;
        auto schedule = [&](const AdaptiveView* view) {
            return selection_.each(scenes, runtime, [&](unsigned index, auto& object) {
                auto* policy = object.template getComponent<AdaptiveUpdate>();
                unsigned layers = 1;
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
                if (auto* mask = object.template getComponent<RenderMask>()) layers = mask->bits;
#endif
                policy->schedule(view, object.transform().position, index, frame_, layers);
            });
        };
        const int selected = scenes.camera(runtime);
        if (selected < 0 || !scenes.view.height) return schedule(nullptr);
        auto* eye = scenes.object(runtime, unsigned(selected));
        const auto* lens = eye ? eye->template getComponent<Camera3D>() : nullptr;
        if (!lens) return schedule(nullptr);
        unsigned mask = ~0u;
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
        if (auto* view = eye->template getComponent<CameraView>()) mask = view->mask;
#endif
        const auto aspect = float(scenes.view.width) / scenes.view.height;
        if (!view_ || !view_->matches(eye->transform(), *lens, aspect, mask))
            view_.emplace(eye->transform(), *lens, aspect, mask);
        else view_->moveTo(eye->transform().position);
        return schedule(&*view_);
    }
};

} // namespace Alpha::Engine
