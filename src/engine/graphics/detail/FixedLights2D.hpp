#pragma once

#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/FixedVisibility2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>

namespace Alpha::Engine::detail {
template<unsigned Capacity, unsigned ShaftCapacity> class FixedLights2D {
    using Point = Point2D;
    using Command = DrawCommand;
    using Texel = Command::TriangleUV::Texel;
    static constexpr int steps = 20;
    struct Ray {
        int x, y;
        int screenX, screenY;
    };
    Command::Point rays_[steps + 1]{};
    typename FixedVisibility2D<Capacity>::Delta deltas_[steps + 1]{};
    Ray directed_[steps + 1]{};
    struct Offset { int x, y; };
    Offset edges_[steps + 1]{};
    Point lastDirection_{};
    float lastUnit_{}, lastHorizontal_{}, lastGain_{};
    struct Pool {
        int x, y, radius;
        unsigned color, glow;
    };
    Pool pools_[Capacity]{};
    struct Shaft {
        int x, y, endX, endY, half;
        unsigned color;
    };
    Shaft shafts_[ShaftCapacity]{};
    int glowRadius_{};
    Texel uv_[steps + 1]{};
    FixedAtlas<3>::Region glow_;
    static unsigned scale(unsigned rgb, float strength) {
        unsigned value = unsigned(255 * std::clamp(strength, 0.f, 1.f));
        return modulate(rgb, value * 0x010101);
    }
    void prepare(const auto& scene, float unit) {
        const auto direction = scene.direction;
        const bool rotate = unit != lastUnit_ || direction != lastDirection_;
        if (!rotate && !scene.aimChanged) return;
        if (rotate) {
            const int dx = std::clamp(FixedMath::fromFloat<16>(direction.x), -65536, 65536);
            const int dy = std::clamp(FixedMath::fromFloat<16>(direction.y), -65536, 65536);
            const int range = FixedMath::fromFloat<14>(scene.range);
            const int pixels = FixedMath::fromFloat<12>(scene.range * unit);
            auto distance = [range](int d) {
                return std::clamp(int((static_cast<long long>(d) * range) / (1 << 23)), -32767, 32767);
            };
            auto projected = [pixels](int d) { return int((static_cast<long long>(d) * pixels) >> 16); };
            for (int i = 0; i <= steps; ++i) {
                const auto r = rays_[i];
                const int x = (dx * r.x - dy * r.y) >> 12;
                const int y = (dy * r.x + dx * r.y) >> 12;
                directed_[i] = {x, y, projected(x), projected(y)};
                deltas_[i] = {short(distance(x)), short(distance(y))};
            }
        }
        int fractions[steps + 1];
        scene.sight.fractions14(deltas_, fractions);
        for (int i = 0; i <= steps; ++i) {
            const auto& ray = directed_[i];
            const int fraction = fractions[i];
            auto clipped = [fraction](int value) {
                return int((static_cast<long long>(value) * fraction) >> 14);
            };
            edges_[i] = {clipped(ray.screenX), clipped(ray.screenY)};
            uv_[i] = {static_cast<unsigned char>(glow_.area.u + 32 + (31 * clipped(ray.x)) / 65536),
                      static_cast<unsigned char>(glow_.area.v + 32 - (31 * clipped(ray.y)) / 65536)};
        }
        lastUnit_ = unit;
        lastDirection_ = direction;
    }

  public:
    bool loadBatch(SpriteBatch2D& batch, float angle) {
        alignas(4) std::uint16_t pixels[64 * 64];
        for (int y = -32; y < 32; ++y)
            for (int x = -32; x < 32; ++x) {
                int t = std::max(0, 1024 - x * x - y * y);
                pixels[(y + 32) * 64 + x + 32] = pixel(0x010101 * ((t * t * 255) >> 20));
            }
        auto region = batch.atlas().insert({pixels, 64, 64, 1});
        if (!region) return false;
        glow_ = *region;
        return configure(angle);
    }
    bool configure(float angle) {
        lastUnit_ = 0;
        for (int i = 0; i <= steps; ++i) {
            unsigned a = FixedMath::phaseFromDegrees(angle * (float(i) / steps - .5f));
            rays_[i] = {short(FixedMath::cos12(a)), short(FixedMath::sin12(a))};
        }
        return true;
    }
    static unsigned tint(unsigned color, unsigned ambient) {
        return modulate(color, ambient);
    }
    bool draw(const auto& scene, SpriteBatch2D& batch, UI::WidgetArea area, const CameraProjection2D& camera,
              Point lantern, const auto& style, auto& actors) {
        const unsigned cone = style.coneColor();
        const float gain = style.coneGain();
        auto& frame = batch.frame();
        auto project = [&](Point p) { return camera.project(p, area.x, area.y, area.w, area.h); };
        float unit = area.h / (2 * camera.halfHeight);
        DrawSurface surface{batch.page(glow_.page), 1};
        const float horizontal = area.w / (2 * camera.halfWidth);
        if (scene.dirty || unit != lastUnit_ || horizontal != lastHorizontal_ || gain != lastGain_) {
            unsigned i = 0;
            for (const auto& light : scene.sources) {
                Point centre = light.at + light.direction * (light.radius * .32f);
                float diameter = light.radius * (light.cutoff > 0 ? 1.2f : 1.6f) * unit;
                if (!(diameter > 0 && diameter <= 511)) return false;
                pools_[i++] = {FixedMath::fromFloat<8>(centre.x * horizontal),
                               FixedMath::fromFloat<8>(-centre.y * unit), FixedMath::fromFloat<8>(diameter) >> 1,
                               scale(light.rgb, light.intensity * .2f),
                               light.glow.brightness > 0 ? scale(light.glow.color, gain * light.glow.brightness) : 0};
            }
            i = 0;
            for (const auto& beam : scene.shafts) {
                auto px = [&](float x) { return FixedMath::fromFloat<8>(x * horizontal); };
                auto py = [&](float y) { return FixedMath::fromFloat<8>(-y * unit); };
                shafts_[i++] = {px(beam.origin.x), py(beam.origin.y),
                                px(beam.origin.x + beam.slope * beam.drop), py(beam.origin.y - beam.drop),
                                std::max(256, px(beam.halfWidth)), scale(beam.color, beam.intensity * .32f)};
            }
            glowRadius_ = FixedMath::fromFloat<8>(1.65f * unit) >> 1;
            lastHorizontal_ = horizontal;
            lastGain_ = gain;
        }
        const Point origin = project({});
        const int ox = FixedMath::fromFloat<8>(origin.x), oy = FixedMath::fromFloat<8>(origin.y);
        auto pool = [&](int x, int y, int half, unsigned rgb) {
            if (!rgb) return true;
            auto pixel = [](int v) { return short((v + 128 - (v < 0)) >> 8); };
            short l = pixel(x-half), r = pixel(x+half), t = pixel(y-half), b = pixel(y+half);
            if (r <= area.x || b <= area.y || l >= area.x+area.w || t >= area.y+area.h) return true;
            const auto& uv = glow_.area;
            return frame.submitScreenQuad({l,t}, {r,b}, rgb, uv, surface);
        };
        for (unsigned i = 0; i < scene.sources.size(); ++i) {
            const auto& light = pools_[i];
            const auto cx = static_cast<long long>(ox) + light.x, cy = static_cast<long long>(oy) + light.y;
            if (cx < -524288 || cx > 524288 || cy < -524288 || cy > 524288) continue;
            if (!pool(int(cx), int(cy), light.radius, light.color) ||
                !pool(int(cx), int(cy), glowRadius_, light.glow)) return false;
        }
        for (unsigned i = 0; i < scene.shafts.size(); ++i) {
            const auto& beam = shafts_[i];
            if (!beam.color) continue;
            auto pixel = [](int offset, int value) {
                return int((static_cast<long long>(offset) + value + 128) >> 8);
            };
            int x = pixel(ox, beam.x), end = pixel(ox, beam.endX);
            int y = pixel(oy, beam.y), bottom = pixel(oy, beam.endY), half = beam.half >> 8;
            if (bottom <= area.y || y >= area.y + area.h || bottom <= y ||
                std::min(x, end) - half < -1023 || std::max(x, end) + half > 1023 ||
                y < -1023 || bottom > 1023) continue;
            const auto& uv = glow_.area;
            if (!frame.submit({{{short(x - half), short(y)}, {short(x + half), short(y)},
                                {short(end + half), short(bottom)}, {short(end - half), short(bottom)}},
                               beam.color, uv.u, static_cast<unsigned char>(uv.v + 32), 64, 32, surface}))
                return false;
        }
        auto lamp = project(lantern);
        if (!frame.drawQuad(Transform{{lamp.x, lamp.y, 0}}, 5*unit, 5*unit, scale(cone, gain * .65f),
                            glow_.area, surface)) return false;
        auto p = project(scene.sight.origin);
        prepare(scene, unit);
        const int x = FixedMath::fromFloat<12>(p.x), y = FixedMath::fromFloat<12>(p.y);
        Command q{};
        q.points[0] = {short(p.x), short(p.y)};
        q.surface = surface;
        q.color = scale(cone, gain);
        q.u = glow_.area.u;
        q.v = glow_.area.v;
        q.w = q.h = 64;
        q.mapping.mapped = true;
        q.mapping.corners[0] = {static_cast<unsigned char>(q.u + 32), static_cast<unsigned char>(q.v + 32)};
        for (int i = 0; i <= steps; ++i) {
            q.points[2] = q.points[3] = {short((static_cast<long long>(x) + edges_[i].x) / 4096),
                                          short((static_cast<long long>(y) - edges_[i].y) / 4096)};
            q.mapping.corners[2] = uv_[i];
            if (i && !frame.submit(q)) return false;
            q.points[1] = q.points[2];
            q.mapping.corners[1] = uv_[i];
        }
        return actors();
    }
};
}
