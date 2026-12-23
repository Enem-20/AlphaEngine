#pragma once

#include <Alpha/Engine/LightShaft2D.hpp>
#include <Alpha/Engine/detail/StaticLightGrid2D.hpp>

namespace Alpha::Engine::detail {
class ShaftLighting2D {
    struct ShadowInterval {
        float centre, halfWidth, inversePenumbra;
    };
    std::vector<ShadowInterval> intervals_;

    void projectShadows(const LightShaft2D& shaft, std::span<const Occluder2D> blockers,
                        float depth, float radius, float texel, float spread, float rise = 0) {
        intervals_.clear();
        if (depth <= -rise) return;
        for (const auto& box : blockers) {
            float top = std::max(-rise, shaft.origin.y - box.centre.y - box.half.y);
            float bottom = std::min(depth, shaft.origin.y - box.centre.y + box.half.y);
            if (top >= bottom) continue;
            float centre = box.centre.x - shaft.origin.x - shaft.slope * ((top + bottom) * .5f);
            float width = box.half.x + std::abs(shaft.slope) * ((bottom - top) * .5f);
            const float penumbra = texel * .5f + std::min(.34f, (depth - bottom) * spread);
            if (std::abs(centre) < width + radius + penumbra)
                intervals_.push_back({centre, width, .5f / penumbra});
        }
    }

    float transmission(float offset) const {
        float amount = 1;
        for (const auto& shadow : intervals_) {
            const float edge = std::abs(offset - shadow.centre) - shadow.halfWidth;
            amount = std::min(amount, ViewLight2D::smooth(.5f + edge * shadow.inversePenumbra));
            if (amount == 0) break;
        }
        return amount;
    }

    void apertureBand(const LightRegion2D& region, const LightShaft2D& shaft, std::span<const Occluder2D> blockers,
                      unsigned row, float depth, Vec3 color, float spread) {
        const float dx = region.dx;
        const float slope = std::abs(shaft.slope);
        if (slope < .001f || shaft.apertureHeight <= 0) return;
        const float base = shaft.sectionBase();
        const float low = std::max(base, -depth);
        const float high = std::min(base + shaft.sectionHeight(), shaft.drop - depth);
        if (low >= high) return;
        const float span = (high - low) * slope;
        const float blur = dx + .12f * shaft.halfWidth + .12f * (depth + low) / shaft.drop;
        const float width = shaft.halfWidth + blur;
        const float centre = shaft.origin.x + depth * shaft.slope;
        const float left = centre + std::min(low * shaft.slope, high * shaft.slope);
        const unsigned end = std::min(region.cols, region.column(left + span + width) + 1);
        if (left - width >= region.x0 + region.cols * dx || left + span + width <= region.x0) return;
        const float radius = width + std::max(std::abs(low), std::abs(high)) * slope;
        projectShadows(shaft, blockers, depth, radius, dx, spread, high);
        for (unsigned x = region.column(left - width); x < end; ++x) {
            auto& sample = region.at(x, row);
            const float offset = region.point(x, row).x - centre;
            const float from = std::max(low * slope, (shaft.slope > 0 ? offset : -offset) - width);
            const float to = std::min(high * slope, (shaft.slope > 0 ? offset : -offset) + width);
            if (to <= from) continue;
            const float height = (from + to) * .5f / slope;
            const float t = (depth + height) / shaft.drop;
            const float coverage = ViewLight2D::smooth((to - from) / (2 * width));
            float energy = shaft.intensity * shaft.sections * coverage * (1 - t) * (1 + .65f * t) *
                           transmission(offset);
            sample.light.x += color.x * energy * .32f;
            sample.light.y += color.y * energy * .32f;
            sample.light.z += color.z * energy * .32f;
            sample.scatter += energy * .48f;
        }
    }

  public:
    void paint(const LightRegion2D& region, const LightShaft2D& shaft, std::span<const Occluder2D> blockers, float spread) {
        const float dx = region.dx;
        if (!shaft.valid() || !shaft.intensity) return;
        const auto start = shaft.origin;
        const float r = float(shaft.color >> 16 & 255) / 255;
        const float g = float(shaft.color >> 8 & 255) / 255;
        const float b = float(shaft.color & 255) / 255;
        for (unsigned y = 0; y < region.rows; ++y) {
            const float offsetY = start.y - (region.point(0, y).y);
            if (offsetY < -shaft.apertureHeight || offsetY >= shaft.drop) continue;
            apertureBand(region, shaft, blockers, y, offsetY, {r, g, b}, spread);
            const bool pane = offsetY < 0;
            const float depth = std::max(0.f, offsetY);
            float t = depth / shaft.drop;
            float centre = start.x + depth * shaft.slope;
            const float blur = dx * .65f + t * .38f;
            const float core = shaft.halfWidth + blur;
            const float radius = core + (pane ? .36f : .68f + t * .86f);
            if (centre - radius >= region.x0 + region.cols * dx || centre + radius <= region.x0) continue;
            const float floor = ViewLight2D::smooth(1 - std::abs(t - .80f) / .18f);
            const float fade = (1 - t) * (1 + .8f * t);
            const float rim = 1 - .45f * ViewLight2D::smooth(std::abs(shaft.slope) * shaft.apertureHeight);
            const float gain = shaft.intensity * (pane ? 2.2f * ViewLight2D::smooth(
                (shaft.apertureHeight + offsetY) / .25f) : fade * rim);
            projectShadows(shaft, blockers, depth, radius, dx, spread);
            unsigned end = std::min(region.cols, region.column(centre + radius) + 1);
            for (unsigned x = region.column(centre - radius); x < end; ++x) {
                auto& s = region.at(x, y);
                float offset = region.point(x, y).x - centre;
                const float distance = std::abs(offset);
                if (distance >= radius) continue;
                const float incoming = gain * transmission(offset);
                if (incoming <= 0) continue;
                float direct = ViewLight2D::smooth((core - distance) / (2 * blur));
                float halo = ViewLight2D::smooth(1 - distance / radius);
                float pool = floor * (.48f * direct + .82f * halo);
                float power = incoming * (direct + .22f * halo + 2.8f * pool);
                s.light.x += power * r;
                s.light.y += power * g;
                s.light.z += power * b;
                s.scatter += incoming * (pane ? 2.2f * direct + .15f * halo :
                                              1.28f * direct + .43f * halo + .6f * pool);
            }
        }
    }

};
}
