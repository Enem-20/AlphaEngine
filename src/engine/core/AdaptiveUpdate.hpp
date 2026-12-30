#pragma once
#include <Alpha/Engine/FixedMath.hpp>

#include <Alpha/Engine/SceneSpatial.hpp>
#include <Alpha/Engine/SceneSelection.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <algorithm>
#include <bit>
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

    enum class Band { Full, Distant, Hidden };
    Band classify(Vec3 p, float nearDistance, float farDistance, float radius, unsigned layers) const {
#if ALPHA_PS1
        if (aligned_) {
            if (const auto band = coarseBand(p, nearDistance, farDistance, radius, layers)) return *band;
        }
#endif
        const auto distance = distanceSquared(p);
        if (!(distance > nearDistance * nearDistance && std::isfinite(distance))) return Band::Full;
        if (!visible(p, radius, layers)) return Band::Hidden;
        return distance >= farDistance * farDistance ? Band::Distant : Band::Full;
    }

#if ALPHA_PS1
  private:
    // Conservative broad phase for aligned cameras. Q6 coordinates below
    // 128 keep the squared distance in 30 bits. Ambiguous comparisons and
    // larger worlds fall through to the original binary32 tests.
    std::optional<Band> coarseBand(Vec3 p, float nearDistance, float farDistance, float radius, unsigned layers) const {
        using FixedMath::fromFloat;
        constexpr auto small = [](float v) {
            return (std::bit_cast<unsigned>(v) & 0x7fffffffu) < std::bit_cast<unsigned>(128.f);
        };
        if (!small(p.x) || !small(p.y) || !small(p.z) || !small(eye_.x) || !small(eye_.y) || !small(eye_.z) ||
            !small(nearDistance) || !small(farDistance) || !small(radius)) return {};
        const int x = fromFloat<6>(p.x) - fromFloat<6>(eye_.x);
        const int y = fromFloat<6>(p.y) - fromFloat<6>(eye_.y);
        const int z = fromFloat<6>(eye_.z) - fromFloat<6>(p.z);
        const int square = x*x + y*y + z*z;
        // Each difference loses <2 units and the threshold loses <1.
        // 2*sqrt(3) + 1 plus rounding is below five units.
        const int close = fromFloat<6>(nearDistance), distant = fromFloat<6>(farDistance);
        auto below = [&](int t) { return t > 5 && square < (t-5)*(t-5); };
        auto above = [&](int t) { return square > (t+5)*(t+5); };
        if (below(close)) return Band::Full;
        if (!above(close)) return {};
        if (!(mask_ & layers)) return Band::Hidden;
        const int r = fromFloat<6>(radius), reach = z + r;
        if (reach < -4) return Band::Hidden;
        auto supported = [](float slope) {
            return std::bit_cast<unsigned>(slope) - 1 < std::bit_cast<unsigned>(4.f);
        };
        if (reach <= 4 || !supported(horizontal_) || !supported(vertical_)) return {};
        // Q14 slopes times a Q6 reach. Truncation of reach costs at most
        // 3*4 units, slope <2, position <2 and radius <1. Allow 20 for
        // these errors, the plane bias and the final shift.
        auto margin = [&](float slope, int axis) {
            return r + ((fromFloat<14>(slope) * reach) >> 14) - std::abs(axis);
        };
        const int gap = std::min(margin(horizontal_, x), margin(vertical_, y));
        if (gap < -20) return Band::Hidden;
        if (gap <= 20) return {};
        if (below(distant)) return Band::Full;
        if (above(distant)) return Band::Distant;
        return {};
    }
#endif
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
#if ALPHA_PS1
        return FixedMath::nonnegative(nearDistance) && FixedMath::nonnegative(farDistance) &&
               FixedMath::orderKey(farDistance) >= FixedMath::orderKey(nearDistance) && FixedMath::nonnegative(radius) &&
               FixedMath::finiteSum(nearDistance, farDistance, radius) && farInterval && hiddenInterval;
#else
        return nearDistance >= 0 && farDistance >= nearDistance && radius >= 0 &&
               FixedMath::finiteSum(nearDistance, farDistance, radius) && farInterval && hiddenInterval;
#endif
    }

    void schedule(const AdaptiveView* view, Vec3 position, unsigned id, unsigned tick, unsigned layers = 1) {
        unsigned stride = 1;
        bool seen = true;
        if (enabled && view && view->valid() && valid()) {
            const auto band = view->classify(position, nearDistance, farDistance, radius, layers);
            seen = band != AdaptiveView::Band::Hidden;
            if (!seen) stride = hiddenInterval;
            else if (band == AdaptiveView::Band::Distant) stride = farInterval;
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
