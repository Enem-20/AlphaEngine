#pragma once

#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>
#include <array>

namespace Alpha::Engine::detail {
struct DustMotion2D {
    static void sample(const auto& shafts, const auto& settings, float time, auto&& emit) {
        unsigned seed = 0xa32d593b;
        auto random = [&] {
            seed = seed * 1664525u + 1013904223u;
            return float(seed >> 8) / 16777216.f;
        };
        for (const auto& shaft : shafts) {
            for (unsigned i = 0; i < settings.count; ++i) {
                float phase = random() * 6.2831853f;
                float speed = settings.speed + settings.variation * random();
                float cycle = random() + time * speed;
                float scale = settings.size + settings.spread * random();
                float t = cycle - std::floor(cycle);
                float depth = t * shaft.drop;
                float height = shaft.sectionBase() + shaft.sectionHeight() * random();
                float drift = shaft.halfWidth * std::sin(phase + time * settings.drift);
                auto at = shaft.origin + Point2D{depth * shaft.slope + drift, height - depth};
                float sparkle = .67f + .33f * std::sin(phase * 3 + time * settings.shimmer);
                emit(at, scale, settings.brightness * sparkle * ViewLight2D::smooth(std::min(t, 1 - t) * 12));
            }
        }
    }
};

template<class Motion = DustMotion2D>
class BeamDust2D {
  public:
    void prepare(auto& context) const {
        if constexpr (requires { context.style.dust(); }) {
            auto settings = context.style.dust();
            if (context.scene.shafts.empty() || !settings.count) return;
            auto& glow = context.map.glow();
            auto w = glow.width(), h = glow.height();
            Motion::sample(context.scene.shafts, settings, context.style.time, [&](Point2D at, float scale, float power) {
                float light = context.map.scatterAt(at);
                if (light <= .02f) return;
                auto p = context.camera.project(at, 0, 0, w, h);
                float size = std::clamp(scale * h / (2 * context.camera.halfHeight), .6f, 2.8f);
                float gain = power * std::min(light, 1.f) * size * size * .08f;
                int x = int(std::floor(p.x - .5f)), y = int(std::floor(p.y - .5f));
                float u = p.x - .5f - x, v = p.y - .5f - y;
                glow.add(x, y, gain * (1 - u) * (1 - v));
                glow.add(x + 1, y, gain * u * (1 - v));
                glow.add(x, y + 1, gain * (1 - u) * v);
                glow.add(x + 1, y + 1, gain * u * v);
            });
        }
    }
};

class SourceGlow2D {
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

  public:
    bool draw(auto& context) const {
        auto& batch = context.batch;
        const auto& scene = context.scene;
        const auto& camera = context.camera;
        auto area = context.area;
        float time = context.style.time;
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
