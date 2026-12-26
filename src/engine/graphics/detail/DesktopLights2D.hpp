#pragma once

#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>
#include <Alpha/Engine/detail/LightEffects2D.hpp>
#include <array>
#include <tuple>

namespace Alpha::Engine {
struct DesktopLightSettings2D {
    StaticLightShadows2D staticShadows;
    PointShadow2D lanternShadow{.95f, .18f};
    std::array<float, 3> lanternColor{1, .65f, .32f};
    float lanternRadius{4.1f}, lanternInner{.6f};
    bool operator==(const DesktopLightSettings2D&) const = default;
};
}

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
    Visibility2D shadows_;
    ViewLight2D view_{};
    std::vector<Occluder2D> casters_;
    std::size_t fixedCasters_{};
    std::vector<LightSource2D> baked_;
    DesktopLightSettings2D lastSettings_;
    Point lastViewpoint_{}, lastLantern_{};
    float lastStrength_{}, overlayFrame_{};
    bool geometryChanged_{true}, castersChanged_{};

    bool update(const auto& scene, UI::WidgetArea area, const CameraProjection2D& camera, Vec3 ambient,
                Point lantern, float strength, const DesktopLightSettings2D& settings, bool shaderChanged) {
        const bool staticChanged = settings.staticShadows != lastSettings_.staticShadows;
        const bool bake = scene.dirty || castersChanged_ || staticChanged || map_.changed(area.w, area.h, camera);
        if (scene.dirty) {
            baked_.clear();
            for (const auto& light : scene.sources)
                baked_.push_back({light.at, float(light.rgb >> 16) / 255, float((light.rgb >> 8) & 255) / 255,
                                  float(light.rgb & 255) / 255, light.intensity, light.inner, light.radius,
                                  light.direction, light.cutoff});
        }
        bool background = map_.setAmbient(ambient);
        if (bake) map_.update(area.w, area.h, camera, baked_, casters_,
                              {scene.shafts.data(), scene.shafts.size()}, scene.dirty || castersChanged_,
                              settings.staticShadows);
        const Point viewpoint = scene.sight.origin;
        bool moved = geometryChanged_ || castersChanged_ || lastLantern_ != lantern ||
                     settings.lanternRadius != lastSettings_.lanternRadius;
        if (moved) shadows_.cast(lantern, casters_, settings.lanternRadius);
        bool changed = bake || background || viewpoint != lastViewpoint_ || moved || strength != lastStrength_ ||
                       settings != lastSettings_ || shaderChanged;
        if (changed || scene.aimChanged) {
            view_.direction = scene.direction;
            const auto [r, g, b] = settings.lanternColor;
            map_.exposeDirectional(viewpoint, view_,
                                   {lantern, r, g, b, strength, settings.lanternInner, settings.lanternRadius},
                                   shadows_, 1, !changed, settings.lanternShadow);
            lastLantern_ = lantern;
            lastViewpoint_ = viewpoint;
            lastStrength_ = strength;
            lastSettings_ = settings;
        }
        geometryChanged_ = false;
        castersChanged_ = false;
        return changed || scene.aimChanged;
    }

  public:
    void clearObstacles() {
        casters_.erase(casters_.begin(), casters_.begin() + fixedCasters_);
        fixedCasters_ = 0;
        geometryChanged_ = true;
    }
    void obstacle(Point centre, Point half, bool casts) {
        if (casts) {
            casters_.insert(casters_.begin() + fixedCasters_, Occluder2D{centre, half});
            ++fixedCasters_;
            geometryChanged_ = true;
        }
    }
    void spriteShadows(std::span<const Occluder2D> shapes) {
        casters_.resize(fixedCasters_);
        casters_.insert(casters_.end(), shapes.begin(), shapes.end());
        castersChanged_ = true;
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
        const auto settings = [&] {
            if constexpr (requires { style.lighting(); }) return style.lighting();
            else return DesktopLightSettings2D{};
        }();
        bool shaderChanged = map_.selectShader(shader, batch.shaderRuntime());
        bool refresh = update(scene, area, camera, style.ambient(), lantern, style.lanternStrength(), settings,
                              shaderChanged);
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
