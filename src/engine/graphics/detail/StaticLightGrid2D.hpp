#pragma once

#include <Alpha/Engine/LightField2D.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>
#include <Alpha/Engine/Visibility2D.hpp>
#include <cstring>
#include <limits>

namespace Alpha::Engine::detail {
struct Irradiance2D {
    Vec3 light{};
    float scatter{};

    Irradiance2D mix(const Irradiance2D& b, float t) const {
        return {{light.x + (b.light.x - light.x) * t, light.y + (b.light.y - light.y) * t,
                 light.z + (b.light.z - light.z) * t}, scatter + (b.scatter - scatter) * t};
    }
};

struct LightRegion2D {
    Irradiance2D* cells;
    unsigned stride, cols, rows;
    float x0, y0, dx, dy;

    Irradiance2D& at(unsigned x, unsigned y) const { return cells[y * stride + x]; }
    Point2D point(unsigned x, unsigned y) const { return {x0 + (x + .5f) * dx, y0 - (y + .5f) * dy}; }
    unsigned column(float x) const { return unsigned(std::clamp((x - x0) / dx, 0.f, float(cols))); }
    unsigned row(float y) const { return unsigned(std::clamp((y0 - y) / dy, 0.f, float(rows))); }
};

class StaticLightGrid2D {
    std::vector<Irradiance2D> cells_;
    unsigned stride_{}, height_{};
    Point2D origin_{}, step_{}, fraction_{};
    unsigned refreshed_{};
    std::uint64_t revision_{};

    void fill(int x, int y, int w, int h, auto& paint) {
        if (w <= 0 || h <= 0) return;
        LightRegion2D region{cells_.data() + y * stride_ + x, stride_, unsigned(w), unsigned(h),
                             origin_.x + x * step_.x, origin_.y - y * step_.y, step_.x, step_.y};
        for (int i = 0; i < h; ++i)
            std::fill_n(&region.at(0, i), w, Irradiance2D{});
        refreshed_ += w * h;
        paint(region);
    }

  public:
    unsigned width() const { return stride_; }
    unsigned height() const { return height_; }
    unsigned refreshed() const { return refreshed_; }
    std::uint64_t contentRevision() const { return revision_; }
    bool matches(unsigned cols, unsigned rows) const { return stride_ == cols + 1 && height_ == rows + 1; }
    Point2D fraction() const { return fraction_; }
    std::span<const Irradiance2D> cells() const { return cells_; }
    void update(unsigned cols, unsigned rows, const CameraProjection2D& camera, bool invalidate, auto&& paint) {
        Point2D step{2 * camera.halfWidth / cols, 2 * camera.halfHeight / rows};
        Point2D top{camera.centre.x - camera.halfWidth, camera.centre.y + camera.halfHeight};
        const int w = int(cols + 1), h = int(rows + 1);
        refreshed_ = 0;
        auto reset = [&] {
            ++revision_;
            stride_ = w;
            height_ = h;
            origin_ = top;
            step_ = step;
            fraction_ = {};
            cells_.resize(w * h);
            fill(0, 0, w, h, paint);
        };
        if (invalidate || !matches(cols, rows) || step != step_) return reset();
        float u = (top.x - origin_.x) / step.x, v = (origin_.y - top.y) / step.y;
        if (!(std::abs(u) < w && std::abs(v) < h)) return reset();
        int sx = int(std::floor(u)), sy = int(std::floor(v));
        fraction_ = {u - sx, v - sy};
        if (!sx && !sy) return;
        int keepW = w - std::abs(sx), keepH = h - std::abs(sy);
        if (!keepW || !keepH) return reset();
        ++revision_;
        int left = std::max(0, -sx), first = std::max(0, -sy);
        for (int i = 0; i < keepH; ++i) {
            int row = first + (sy < 0 ? keepH - 1 - i : i);
            auto* dst = cells_.data() + row * w + left;
            std::memmove(dst, dst + (sy * w + sx), keepW * sizeof(Irradiance2D));
        }
        origin_.x += sx * step.x;
        origin_.y -= sy * step.y;
        fill(sx > 0 ? keepW : 0, first, std::abs(sx), keepH, paint);
        fill(0, sy > 0 ? keepH : 0, w, std::abs(sy), paint);
    }
    Irradiance2D sample(unsigned x, unsigned y) const {
        auto* a = cells_.data() + y * stride_ + x;
        if (fraction_.y == 0) return fraction_.x == 0 ? *a : a[0].mix(a[1], fraction_.x);
        auto* b = a + stride_;
        return a[0].mix(a[1], fraction_.x).mix(b[0].mix(b[1], fraction_.x), fraction_.y);
    }
};

// The caster set can change independently of the light positions. Build once
// for a batch, before tracing any source against that exact snapshot.
class LightCasters2D {
    DynamicSpatialStorage storage_;
    std::vector<unsigned> candidates_;
    float localRadius_{};

    // Building a tree and restoring draw order only pays for large batches
    // of local sources. A wide source can skip both operations.
    static float localRadius(std::span<const Occluder2D> solids, std::span<const LightSource2D> lights) {
        constexpr unsigned minLocal = 96;
        if (solids.size() < 512 || lights.size() < minLocal) return 0;
        auto lo = solids.front().centre, hi = lo;
        for (const auto& box : solids) {
            lo.x = std::min(lo.x, box.centre.x);
            lo.y = std::min(lo.y, box.centre.y);
            hi.x = std::max(hi.x, box.centre.x);
            hi.y = std::max(hi.y, box.centre.y);
        }
        const float limit = std::sqrt((hi.x - lo.x) * (hi.y - lo.y)) / 12.f;
        unsigned count{};
        for (const auto& light : lights)
            if (light.radius >= 0 && light.radius <= limit && ++count == minLocal) return limit;
        return 0;
    }

  public:
    void prepare(std::span<const Occluder2D> solids, std::span<const LightSource2D> lights) {
        localRadius_ = localRadius(solids, lights);
        if (!localRadius_) {
            if (!storage_.view().empty()) SpatialIndex(storage_).clear();
            return;
        }
        if (!storage_.resizeStatic(solids.size())) return;
        SpatialIndex(storage_).build(unsigned(solids.size()), [&](unsigned i) {
            const auto& box = solids[i];
            return SpatialItem{SpatialBounds::around({box.centre.x, box.centre.y, 0}, {box.half.x, box.half.y, 0}), i};
        });
    }
    void cast(Visibility2D& shadow, Point2D source, std::span<const Occluder2D> solids, float range) {
        const auto index = storage_.view();
        if (index.empty() || index.size() != solids.size() || !(range >= 0 && range <= localRadius_))
            return shadow.cast(source, solids, range);
        const float margin = 4 * std::numeric_limits<float>::epsilon() *
                             (1 + range + std::abs(source.x) + std::abs(source.y));
        const auto bounds = SpatialBounds::around({source.x, source.y, 0}, {range + margin, range + margin, 0});
        candidates_.clear();
        // Wide lights are cheaper to trace directly than to sort a long list.
        if (!bounds.valid() || index.query(bounds, [&](unsigned i) {
                candidates_.push_back(i);
                return candidates_.size() >= solids.size() / 12;
            }))
            return shadow.cast(source, solids, range);
        std::sort(candidates_.begin(), candidates_.end());
        shadow.castSelected(source, solids, range, candidates_);
    }
};

class PointLights2D {
    std::vector<Visibility2D> shadows_;
    LightCasters2D casters_;

  public:
    size_t size() const { return shadows_.size(); }
    void prepare(std::span<const LightSource2D> lights, std::span<const Occluder2D> solids) {
        shadows_.resize(lights.size());
        casters_.prepare(solids, lights);
        for (size_t i = 0; i < lights.size(); ++i)
            casters_.cast(shadows_[i], lights[i].position, solids, lights[i].radius);
    }
    void paint(const LightRegion2D& region, std::span<const LightSource2D> lights, PointShadow2D shadow) const {
        const float texel = std::max(region.dx, region.dy);
        for (size_t i = 0; i < lights.size(); ++i) {
            const auto& lamp = lights[i];
            const float emitterRadius = shadow.emitterRadius * std::min(1.f, lamp.radius * .25f);
            auto x1 = region.column(lamp.position.x - lamp.radius);
            auto x2 = std::min(region.cols, 1 + region.column(lamp.position.x + lamp.radius));
            auto y1 = region.row(lamp.position.y + lamp.radius);
            auto y2 = std::min(region.rows, 1 + region.row(lamp.position.y - lamp.radius));
            for (auto y = y1; y < y2; ++y)
                for (auto x = x1; x < x2; ++x) {
                    auto p = region.point(x, y);
                    float power = lamp.sampleUnobstructed(p);
                    if (power <= 0) continue;
                    power *= std::lerp(1 - shadow.opacity, 1.f,
                                      shadows_[i].transmission(p - lamp.position, emitterRadius, texel));
                    auto& light = region.at(x, y).light;
                    light.x += lamp.r * power;
                    light.y += lamp.g * power;
                    light.z += lamp.b * power;
                }
        }
    }
};
}
