#pragma once

#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/detail/GpuSightFog2D.hpp>
#include <Alpha/Engine/detail/FramePixels.hpp>
#include <Alpha/Engine/Visibility2D.hpp>
#include <algorithm>
#include <cmath>
#include <bit>
#include <cstring>
#include <vector>

namespace Alpha::Engine::detail {
class SightFog2D {
    using Point = Point2D;
    using Box = Occluder2D;
    using Camera = CameraProjection2D;
    using Area = UI::WidgetArea;
    struct Blocker {
        Box box;
        float opacity, falloffDistance;
    };
    struct Bounds {
        Point low, high;
        float opacity, falloffDistance;
        unsigned first{}, last{};
    };
    std::vector<Blocker> blockers_;
    std::vector<Bounds> relative_;
    FramePixels pixels_;
    GpuSightFog2D<Runtime> gpu_;
    Point eye_{}, lastEye_{};
    Camera lastCamera_{};
    float opacity_{}, softness_{.2f};
    unsigned width_{}, height_{}, revision_{};
    bool dirty_{true};
    static constexpr unsigned resolution = 160;

    static bool intersect(float delta, float inverse, float low, float high, float& entry, float& exit) {
        if (!delta) return low <= 0 && high >= 0;
        const float a = low * inverse, b = high * inverse;
        entry = std::max(entry, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
        return entry <= exit;
    }

    float coverage(const Bounds& box, float entry, float exit, float depth, float inverseSoftness) const {
        const float behind = (1 - exit) * depth;
        const float edge = ViewLight2D::smooth(behind * inverseSoftness);
        float value = box.opacity * edge;
        if (box.opacity < 1) {
            const float observerDistance = entry * depth;
            const float reach = box.falloffDistance > 0
                ? std::min(observerDistance, softness_ + box.falloffDistance) : observerDistance;
            if (behind >= reach) return 0;
            const float fadeStart = std::min(softness_, reach * .5f);
            value *= 1 - ViewLight2D::smooth((behind - fadeStart) / (reach - fadeStart));
        }
        return value;
    }

    // All rays in one row share their vertical slab intersection. Restrict
    // the horizontal tests to columns reaching the near side of each box.
    void raster(std::uint8_t* pixels, Point corner, float dx, float dy) {
        float delta[resolution], inverse[resolution];
        for (unsigned x = 0; x < width_; ++x) {
            delta[x] = (corner.x + (x + .5f) * dx) - eye_.x;
            inverse[x] = delta[x] ? 1 / delta[x] : 0;
        }
        // The horizontal reach of each blocker is the same in every row.
        for (auto& box : relative_) {
            box.first = box.low.x > 0 ?
                unsigned(std::lower_bound(delta, delta + width_, box.low.x) - delta) : 0;
            box.last = box.high.x < 0 ?
                unsigned(std::upper_bound(delta, delta + width_, box.high.x) - delta) : width_;
        }
        const float inverseSoftness = 1 / softness_;
        for (unsigned y = 0; y < height_; ++y) {
            const float v = (corner.y - (y + .5f) * dy) - eye_.y;
            const float inverseY = v ? 1 / v : 0;
            float amount[resolution]{};
            for (const auto& box : relative_) {
                if (std::max(0.f, v) < box.low.y || std::min(0.f, v) > box.high.y) continue;
                float start = 0, end = 1;
                if (!intersect(v, inverseY, box.low.y, box.high.y, start, end)) continue;
                for (unsigned x = box.first; x < box.last; ++x) {
                    if (amount[x] >= box.opacity) continue;
                    float entry = start, exit = end;
                    if (!intersect(delta[x], inverse[x], box.low.x, box.high.x, entry, exit)) continue;
                    const float depth = std::max(std::abs(delta[x]), std::abs(v));
                    amount[x] = std::max(amount[x], coverage(box, entry, exit, depth, inverseSoftness));
                }
            }
            // Pack full black RGBA texels so the row can use contiguous stores.
            auto* row = pixels + y * width_ * 4;
            for (unsigned x = 0; x < width_; ++x) {
                const auto alpha = std::uint32_t(int(opacity_ * amount[x] * 255 + .5f));
                const auto rgba = std::endian::native == std::endian::little ? alpha << 24 : alpha;
                std::memcpy(row + x * 4, &rgba, sizeof rgba);
            }
        }
    }

    void updateBlockers() {
        relative_.clear();
        relative_.reserve(blockers_.size());
        for (const auto& [box, opacity, falloffDistance] : blockers_) {
            const auto centre = box.centre - eye_;
            const auto low = centre - box.half, high = centre + box.half;
            if (!(low.x <= 0 && low.y <= 0 && high.x >= 0 && high.y >= 0))
                relative_.push_back({low, high, opacity, falloffDistance});
        }
        lastEye_ = eye_;
    }

    static const Material& surface() {
        static const auto material = [] {
            Material value;
            value.blend = "alpha";
            value.filter = "linear";
            return value;
        }();
        return material;
    }

  public:
    void clear() {
        blockers_.clear();
        relative_.clear();
        dirty_ = true;
    }
    void configure(float opacity, float softness, std::string_view shader = {}) {
        gpu_.shader(shader);
        opacity_ = std::clamp(opacity, 0.f, 1.f);
        softness_ = std::clamp(softness, .01f, 2.f);
        dirty_ = true;
    }

    void add(Point centre, Point half, float opacity = 1, float falloffDistance = 0) {
        if (!(half.x > 0 && half.y > 0 && opacity > 0) ||
            !std::isfinite(centre.x + half.x) || !std::isfinite(centre.y + half.y))
            return;
        blockers_.push_back({{centre, half}, std::min(1.f, opacity), std::max(0.f, falloffDistance)});
        dirty_ = true;
    }

    void aim(Point eye) { eye_ = eye; }
    bool enabled() const { return opacity_ > 0 && !blockers_.empty(); }

    float darkness(Point receiver) const {
        const auto delta = receiver - eye_;
        const Point low{std::min(0.f, delta.x), std::min(0.f, delta.y)};
        const Point high{std::max(0.f, delta.x), std::max(0.f, delta.y)};
        const Point inverse{delta.x ? 1 / delta.x : 0, delta.y ? 1 / delta.y : 0};
        const float depth = std::max(std::abs(delta.x), std::abs(delta.y));
        const float inverseSoftness = 1 / softness_;
        float amount = 0;
        for (const auto& box : relative_) {
            if (box.opacity <= amount) continue;
            if (high.x < box.low.x || low.x > box.high.x || high.y < box.low.y || low.y > box.high.y) continue;
            float entry = 0, exit = 1;
            if (!intersect(delta.x, inverse.x, box.low.x, box.high.x, entry, exit) ||
                !intersect(delta.y, inverse.y, box.low.y, box.high.y, entry, exit)) continue;
            amount = std::max(amount, coverage(box, entry, exit, depth, inverseSoftness));
            if (amount >= 1) return opacity_;
        }
        return opacity_ * amount;
    }

    float darkness(Point receiver, const Box& blocker) const {
        const auto low = blocker.centre - blocker.half, high = blocker.centre + blocker.half;
        const Point face{std::clamp(eye_.x, low.x, high.x), std::clamp(eye_.y, low.y, high.y)};
        const Point delta = face - eye_;
        const float distance = delta.length();
        return distance > 0 ? darkness(face - delta * std::min(1.f, .05f / distance)) : darkness(receiver);
    }

    bool draw(GameFrame& frame, Area area, const Camera& camera, const Runtime* runtime = nullptr) {
        if (!enabled() || area.w <= 0 || area.h <= 0 || !(camera.halfWidth > 0 && camera.halfHeight > 0))
            return true;
        const bool recast = dirty_ || eye_ != lastEye_;
        if (recast) updateBlockers();
        if (runtime && gpu_.prepare(*runtime, camera, eye_, opacity_, softness_, relative_, recast || width_ != 0)) {
            dirty_ = false;
            width_ = 0;
            return gpu_.draw(frame, area);
        }
        const float scale = std::min(1.f, float(resolution) / std::max(area.w, area.h));
        const auto width = std::clamp(unsigned(area.w * scale), 1u, resolution);
        const auto height = std::clamp(unsigned(area.h * scale), 1u, resolution);
        if (recast || width != width_ || height != height_ || camera.centre != lastCamera_.centre ||
            camera.halfWidth != lastCamera_.halfWidth || camera.halfHeight != lastCamera_.halfHeight) {
            width_ = width;
            height_ = height;
            lastCamera_ = camera;
            dirty_ = false;
            auto& pixels = pixels_.edit(false);
            pixels.resize(width * height * 4);
            const float dx = 2 * camera.halfWidth / width, dy = 2 * camera.halfHeight / height;
            const Point corner{camera.centre.x - camera.halfWidth, camera.centre.y + camera.halfHeight};
            raster(pixels.data(), corner, dx, dy);
            if (!++revision_) ++revision_;
        }
        const auto page = pixels_.bind(frame, width, height, revision_);
        if (!page) return false;
        const short l = short(area.x), t = short(area.y), r = short(area.x + area.w), b = short(area.y + area.h);
        return frame.submit({{{l, t}, {r, t}, {r, b}, {l, b}}, 0xffffff, 0, 0,
                             static_cast<unsigned short>(width), static_cast<unsigned short>(height), {*page, &surface()}});
    }
};
}
