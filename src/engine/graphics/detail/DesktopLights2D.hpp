#pragma once

#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>
#include <array>

namespace Alpha::Engine::detail {
class DesktopLights2D {
    using Point = Point2D;
    ShadowMap2D map_;
    Visibility2D vision_, shadows_;
    ViewLight2D view_{};
    std::vector<Occluder2D> solids_, casters_;
    std::vector<LightSource2D> baked_;
    Point lastLantern_{};
    float lastStrength_{};
    bool geometryChanged_{true};

    static TexturePage halo() {
        static constexpr auto pixels = [] {
            std::array<std::uint8_t, 32 * 32 * 4> data{};
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) {
                    float u = (x - 15.5f) / 16, v = (y - 15.5f) / 16;
                    float d = u * u + v * v;
                    float falloff = std::max(0.f, 1 - d);
                    int i = (y * 32 + x) * 4;
                    data[i] = data[i + 1] = data[i + 2] = 255;
                    data[i + 3] = std::uint8_t(145 * falloff * falloff / (1 + 24 * d));
                }
            return data;
        }();
        return {nullptr, 32, 32, 1, pixels.data()};
    }

    void update(const auto& scene, UI::WidgetArea area, const CameraProjection2D& camera, Vec3 ambient,
                Point lantern, float strength) {
        bool bake = scene.dirty || map_.changed(area.w, area.h, camera);
        if (scene.dirty) {
            baked_.clear();
            for (const auto& light : scene.sources)
                baked_.push_back({light.at, float(light.rgb >> 16) / 255, float((light.rgb >> 8) & 255) / 255,
                                  float(light.rgb & 255) / 255, light.intensity, light.inner, light.radius,
                                  light.direction, light.cutoff});
        }
        if (bake) map_.bake(area.w, area.h, camera, ambient, baked_, casters_, .84f,
                            {scene.shafts.data(), scene.shafts.size()});
        if (geometryChanged_ || vision_.origin != scene.sight.origin)
            vision_.cast(scene.sight.origin, solids_, scene.range);
        bool moved = geometryChanged_ || lastLantern_ != lantern;
        if (moved) shadows_.cast(lantern, casters_, 4.1f);
        if (bake || scene.aimChanged || moved || strength != lastStrength_) {
            view_.direction = scene.direction;
            map_.expose(vision_, view_, {lantern, 1, .65f, .32f, strength, .6f, 4.1f}, shadows_);
            lastLantern_ = lantern;
            lastStrength_ = strength;
        }
        geometryChanged_ = false;
    }

  public:
    void obstacle(Point centre, Point half, bool casts) {
        solids_.push_back({centre, half});
        if (casts) casters_.push_back({centre, half});
        geometryChanged_ = true;
    }
    bool load(SpriteBatch2D&, float, const auto& scene, float peripheral) {
        view_ = {scene.direction, scene.cutoff, scene.range, scene.nearRadius, peripheral};
        geometryChanged_ = true;
        return true;
    }
    static unsigned tint(unsigned color, unsigned) { return color; }
    bool draw(const auto& scene, SpriteBatch2D& batch, UI::WidgetArea area, const CameraProjection2D& camera,
              Vec3 ambient, Point lantern, unsigned, float, float strength, float time, auto& actors) {
        if (!actors()) return false;
        update(scene, area, camera, ambient, lantern, strength);
        if (!map_.draw(batch.frame(), area.x, area.y)) return false;
        auto& canvas = batch.canvas();
        float unit = area.h / (2 * camera.halfHeight);
        for (const auto& light : scene.sources) {
            const auto& glow = light.glow;
            if (glow.brightness <= 0) continue;
            auto spot = camera.project(light.at, area.x, area.y, area.w, area.h);
            float phase = time * 7 + glow.seed;
            float intensity = glow.brightness * (.86f + .08f * std::sin(phase) + .06f * std::sin(phase * 2.7f));
            intensity = std::clamp(intensity, 0.f, 2.f);
            float diameter = std::clamp(unit * 1.55f * intensity, 2.f, 511.f);
            if (spot.x + diameter < area.x || spot.y + diameter < area.y ||
                spot.x - diameter > area.x + area.w || spot.y - diameter > area.y + area.h) continue;
            auto& frame = batch.frame();
            auto page = frame.bind(halo());
            if (!page) return false;
            Material flare;
            flare.blend = "additive";
            flare.filter = "linear";
            flare.a = std::min(1.f, intensity);
            if (!frame.drawQuad(Transform{{spot.x, spot.y, 0}}, diameter, diameter, glow.color,
                                {0, 0, 32, 32}, {*page, frame.style(std::move(flare))})) return false;
            int x = int(spot.x), y = int(spot.y);
            int p = std::max(1, int(unit / 22));
            canvas.alpha({x - p / 2, y - p, p, 2 * p}, glow.core, intensity, true);
        }
        return canvas.ok;
    }
};
}
