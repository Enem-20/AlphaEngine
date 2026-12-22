#pragma once

#include <Alpha/Engine/CameraFollow2D.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>

namespace Alpha::Engine::detail {
class FixedLights2D {
    using Point = Point2D;
    using Command = DrawCommand;
    using Texel = Command::TriangleUV::Texel;
    static constexpr int steps = 20;
    Point rays_[steps + 1]{}, edges_[steps + 1]{};
    Texel uv_[steps + 1]{};
    FixedAtlas<3>::Region glow_;
    static unsigned scale(unsigned rgb, float strength) {
        unsigned value = unsigned(255 * std::clamp(strength, 0.f, 1.f));
        return modulate(rgb, value * 0x010101);
    }
    void prepare(const auto& scene) {
        auto direction = scene.direction;
        for (int i = 0; i <= steps; ++i) {
            auto r = rays_[i];
            Point d{direction.x * r.x - direction.y * r.y, direction.y * r.x + direction.x * r.y};
            d = d * scene.sight.fraction(d * scene.range);
            edges_[i] = d * scene.range;
            uv_[i] = {static_cast<unsigned char>(glow_.area.u + 32 + int(31 * d.x)),
                      static_cast<unsigned char>(glow_.area.v + 32 - int(31 * d.y))};
        }
    }

  public:
    void obstacle(Point, Point, bool) {}
    bool load(SpriteBatch2D& batch, float angle, const auto&, float) {
        alignas(4) std::uint16_t pixels[64 * 64];
        for (int y = -32; y < 32; ++y)
            for (int x = -32; x < 32; ++x) {
                int t = std::max(0, 1024 - x * x - y * y);
                pixels[(y + 32) * 64 + x + 32] = pixel(0x010101 * ((t * t * 255) >> 20));
            }
        auto region = batch.atlas().insert({pixels, 64, 64, 1});
        if (!region) return false;
        glow_ = *region;
        for (int i = 0; i <= steps; ++i) {
            unsigned a = FixedMath::phaseFromDegrees(angle * (float(i) / steps - .5f));
            rays_[i] = Point{FixedMath::cos12(a) / 4096.f, FixedMath::sin12(a) / 4096.f};
        }
        return true;
    }
    static unsigned tint(unsigned color, unsigned ambient) {
        return modulate(color, ambient);
    }
    bool draw(const auto& scene, SpriteBatch2D& batch, UI::WidgetArea area, const CameraFollow2D& camera,
              Vec3, Point lantern, unsigned cone, float gain, float, float, auto& actors) {
        if (scene.aimChanged) prepare(scene);
        auto& frame = batch.frame();
        auto project = [&](Point p) { return camera.project(p, area.x, area.y, area.w, area.h); };
        float unit = area.h / (2 * camera.halfHeight);
        DrawSurface surface{batch.page(glow_.page), 1};
        auto pool = [&](Point p, float size, unsigned rgb) {
            auto at = project(p);
            return frame.drawQuad(Transform{{at.x, at.y, 0}}, size * unit, size * unit, rgb, glow_.area, surface);
        };
        for (const auto& light : scene.sources) {
            Point centre = light.at + light.direction * (light.radius * .32f);
            float diameter = light.radius * (light.cutoff > 0 ? 1.2f : 1.6f);
            if (!pool(centre, diameter, scale(light.rgb, light.intensity * .2f))) return false;
            if (light.glow.brightness > 0 &&
                !pool(centre, 1.65f, scale(light.glow.color, gain * light.glow.brightness))) return false;
        }
        if (!pool(lantern, 5, scale(cone, gain * .65f))) return false;
        auto p = project(scene.sight.origin);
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
            q.points[2] = q.points[3] = {short(p.x + edges_[i].x * unit), short(p.y - edges_[i].y * unit)};
            q.mapping.corners[2] = uv_[i];
            if (i && !frame.submit(q)) return false;
            q.points[1] = q.points[2];
            q.mapping.corners[1] = uv_[i];
        }
        return actors();
    }
};
}
