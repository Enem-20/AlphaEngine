#pragma once

#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>
#include <Alpha/Engine/detail/LightEffects2D.hpp>
#include <tuple>

namespace Alpha::Engine::detail {
template<class Scene, class Style>
struct LightPass2D {
    SpriteBatch2D& batch;
    UI::WidgetArea area;
    const CameraProjection2D& camera;
    const Scene& scene;
    const Style& style;
    ShadowMap2D& map;
};

template<class... Effects>
class DesktopLighting2D {
    std::tuple<Effects...> effects_;
    using Point = Point2D;
    ShadowMap2D map_;
    Visibility2D vision_, shadows_;
    ViewLight2D view_{};
    std::vector<Occluder2D> solids_, casters_;
    std::vector<LightSource2D> baked_;
    Point lastLantern_{};
    float lastStrength_{}, overlayFrame_{};
    bool geometryChanged_{true};

    bool update(const auto& scene, UI::WidgetArea area, const CameraProjection2D& camera, Vec3 ambient,
                Point lantern, float strength, bool shaderChanged) {
        bool bake = scene.dirty || map_.changed(area.w, area.h, camera);
        if (scene.dirty) {
            baked_.clear();
            for (const auto& light : scene.sources)
                baked_.push_back({light.at, float(light.rgb >> 16) / 255, float((light.rgb >> 8) & 255) / 255,
                                  float(light.rgb & 255) / 255, light.intensity, light.inner, light.radius,
                                  light.direction, light.cutoff});
        }
        bool background = map_.setAmbient(ambient);
        if (bake) map_.update(area.w, area.h, camera, baked_, casters_,
                              {scene.shafts.data(), scene.shafts.size()}, scene.dirty, .95f);
        bool viewpoint = geometryChanged_ || vision_.origin != scene.sight.origin;
        if (viewpoint)
            vision_.cast(scene.sight.origin, solids_, scene.range);
        bool moved = geometryChanged_ || lastLantern_ != lantern;
        if (moved) shadows_.cast(lantern, casters_, 4.1f);
        bool changed = bake || background || viewpoint || moved || strength != lastStrength_ || shaderChanged;
        if (changed || scene.aimChanged) {
            view_.direction = scene.direction;
            map_.expose(vision_, view_, {lantern, 1, .65f, .32f, strength, .6f, 4.1f}, shadows_, 1, !changed);
            lastLantern_ = lantern;
            lastStrength_ = strength;
        }
        geometryChanged_ = false;
        return changed || scene.aimChanged;
    }

  public:
    void obstacle(Point centre, Point half, bool casts) {
        solids_.push_back({centre, half});
        if (casts) casters_.push_back({centre, half});
        geometryChanged_ = true;
    }
    bool load(const auto& scene, float peripheral) {
        view_ = {scene.direction, scene.cutoff, scene.range, scene.nearRadius, peripheral};
        geometryChanged_ = true;
        return true;
    }
    bool draw(const auto& scene, SpriteBatch2D& batch, UI::WidgetArea area, const CameraProjection2D& camera,
              Point lantern, const auto& style, auto& actors) {
        if (!actors()) return false;
        std::string_view shader;
        if constexpr (requires { style.lightShader(); })
            shader = style.lightShader();
        bool shaderChanged = map_.selectShader(shader, batch.shaderRuntime());
        bool refresh = update(scene, area, camera, style.ambient(), lantern, style.lanternStrength(), shaderChanged);
        if constexpr (requires { style.overlayFrame(); }) {
            float frame = style.overlayFrame();
            refresh |= overlayFrame_ != frame;
            overlayFrame_ = frame;
        } else {
            refresh = true;
        }
        LightPass2D context{batch, area, camera, scene, style, map_};
        auto prepare = [&](auto& effect) {
            if constexpr (requires { effect.prepare(context); }) effect.prepare(context);
        };
        if (refresh) {
            map_.clearOverlay();
            std::apply([&](auto&... effect) { (prepare(effect), ...); }, effects_);
        }
        float time = 0;
        if constexpr (requires { style.time; }) time = style.time;
        if (!map_.draw(batch.frame(), area.x, area.y, time)) return false;
        auto draw = [&](auto& effect) {
            if constexpr (requires { effect.draw(context); }) return effect.draw(context);
            return true;
        };
        if (!std::apply([&](auto&... effect) { return (draw(effect) && ...); }, effects_))
            return false;
        return batch.canvas().ok;
    }
};

using DesktopLights2D = DesktopLighting2D<BeamDust2D<>, SourceGlow2D>;
}
