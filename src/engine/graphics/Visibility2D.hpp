#pragma once

#include <Alpha/Engine/LightSettings2D.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <Alpha/Engine/detail/LightContract2D.hpp>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <array>
#include <span>
#include <utility>

namespace Alpha::Engine {
class Visibility2D {
    static constexpr int side = detail::light::faceSize;
    static_assert(side > 0 && (side & (side - 1)) == 0);
    std::uint64_t revision_{};
    std::array<float, side * 4> limits_{};
    std::array<float, side * 4> clearTo_{};
    std::array<Point2D, side * 4> contacts_{};
    static Point2D ray(int i) {
        float t = (i % side + .5f) * 2 / side - 1;
        switch (i / side) {
        case 0:
            return {1, t};
        case 1:
            return {-t, 1};
        case 2:
            return {-1, -t};
        default:
            return {t, -1};
        }
    }
    static std::pair<int, float> angularPosition(Point2D p) {
        float x = std::abs(p.x), y = std::abs(p.y);
        if (x + y == 0)
            return {0, 0};
        auto slot = [](float t) { return (t + 1) * (side * .5f); };
        if (x >= y)
            return {p.x > 0 ? 0 : 2 * side, slot(p.y / p.x)};
        return {p.y > 0 ? side : 3 * side, slot(-p.x / p.y)};
    }
    static int sector(Point2D delta) {
        const auto [face, slot] = angularPosition(delta);
        return face + std::clamp(int(slot), 0, side - 1);
    }
    float occlusionGap(int i, Point2D delta, float distance) const {
        const auto contact = contacts_[i];
        float gap = limits_[i] - distance;
        if (contact.x != 0) gap = std::max(gap, (contact.x - delta.x) * std::copysign(1.f, contact.x));
        if (contact.y != 0) gap = std::max(gap, (contact.y - delta.y) * std::copysign(1.f, contact.y));
        return gap;
    }

  public:
    Point2D origin{};
    static constexpr int rayCount = detail::light::rayCount;
    std::uint64_t revision() const { return revision_; }
    void forEachRay(auto emit) const {
        for (int i = 0; i < rayCount; ++i)
            emit(limits_[i], clearTo_[i], contacts_[i]);
    }
    void cast(Point2D source, std::span<const Occluder2D> geometry, float range) {
        trace(source, range, geometry.size(), [&](auto i) { return geometry[i]; });
    }
    // Indices refer to the same geometry snapshot and retain submission order
    // for equal-distance contacts along a wall.
    void castSelected(Point2D source, std::span<const Occluder2D> geometry, float range,
                      std::span<const unsigned> indices) {
        for (auto i : indices)
            if (i >= geometry.size()) return cast(source, geometry, range);
        trace(source, range, indices.size(), [&](auto i) { return geometry[indices[i]]; });
    }

  private:
    inline static std::atomic<std::uint64_t> next_{1};
    void trace(Point2D source, float range, std::size_t count, auto at) {
        revision_ = next_.fetch_add(1, std::memory_order_relaxed);
        origin = source;
        limits_.fill(range);
        contacts_.fill({});
        for (std::size_t n = 0; n < count; ++n) {
            const auto box = at(n);
            auto delta = box.centre - source;
            auto lo = delta - box.half, hi = delta + box.half;
            if (lo.x > range || lo.y > range || hi.x < -range || hi.y < -range)
                continue;
            if (lo.x <= 0 && hi.x >= 0 && lo.y <= 0 && hi.y >= 0)
                continue;
            const Point2D contact{std::clamp(0.f, lo.x, hi.x), std::clamp(0.f, lo.y, hi.y)};
            int first = sector(delta);
            int a = 0, b = 0;
            for (auto corner : {lo, hi, Point2D{lo.x, hi.y}, Point2D{hi.x, lo.y}}) {
                int shift = (sector(corner) - first + 6 * side) % (4 * side) - 2 * side;
                a = std::min(a, shift);
                b = std::max(b, shift);
            }
            for (int k = a; k <= b; ++k) {
                int i = (first + k + 4 * side) % (4 * side);
                auto d = ray(i);
                float x0 = lo.x / d.x, x1 = hi.x / d.x, y0 = lo.y / d.y, y1 = hi.y / d.y;
                float t = std::max(std::min(x0, x1), std::min(y0, y1));
                if (t >= 0 && t < limits_[i] && t <= std::min(std::max(x0, x1), std::max(y0, y1))) {
                    limits_[i] = t;
                    contacts_[i] = contact;
                }
            }
        }
        for (int i = 0; i < 4 * side; ++i) {
            float nearest = limits_[i];
            for (int k : {-2, -1, 1, 2})
                nearest = std::min(nearest, limits_[(i + k + 4 * side) % (4 * side)]);
            clearTo_[i] = nearest;
        }
    }
  public:
    float clear(Point2D delta, float softness = .25f) const {
        float gap = limits_[sector(delta)] - std::max(std::abs(delta.x), std::abs(delta.y));
        return std::clamp(1 + gap / std::max(.001f, softness), 0.f, 1.f);
    }
    float filtered(Point2D delta, float softness) const {
        const int i = sector(delta);
        const float distance = std::max(std::abs(delta.x), std::abs(delta.y));
        if (distance <= clearTo_[i]) return 1;
        float inverse = 1.f / std::max(softness, .001f);
        auto sample = [&](int offset) {
            const float gap = occlusionGap((i + offset + 4 * side) % (4 * side), delta, distance);
            return std::clamp(1.f + gap * inverse, 0.f, 1.f);
        };
        return (sample(-2) + 2 * sample(-1) + 3 * sample(0) + 2 * sample(1) + sample(2)) / 9;
    }
    float transmission(Point2D delta, float emitterRadius, float texel) const {
        constexpr int mask = 4 * side - 1;
        const float distance = std::max(std::abs(delta.x), std::abs(delta.y));
        if (distance <= .001f) return 1;
        const auto [face, slot] = angularPosition(delta);
        const float angle = face + slot;
        const int index = int(angle);
        const float blocker = std::min({clearTo_[index & mask], clearTo_[(index - 5) & mask],
                                       clearTo_[(index + 5) & mask]});
        if (distance <= blocker) return 1;
        const float penumbra = emitterRadius * std::max(0.f, distance - blocker) /
                               std::max(.02f, blocker);
        const float spread = std::min(6.f, penumbra * (side * .5f) / distance);
        const float inverseTexel = 1 / std::max(.001f, texel);
        auto visibility = [&](int i) {
            return std::clamp(1.f + occlusionGap(i & mask, delta, distance) * inverseTexel, 0.f, 1.f);
        };
        auto sample = [&](float offset) {
            const float position = angle + offset + 4 * side - .5f;
            const int first = int(position);
            return std::lerp(visibility(first), visibility(first + 1), position - first);
        };
        const float centre = sample(0);
        return spread > 0 ? (sample(-spread) + 2 * centre + sample(spread)) * .25f : centre;
    }
    bool sees(Point2D target, Point2D direction, float cutoff, float range, float nearRadius) const {
        auto d = target - origin;
        float distance = d.length();
        return distance <= range && (distance <= nearRadius || direction.dot(d) >= distance * cutoff) &&
               clear(d, .01f) > 0;
    }
};

struct ViewLight2D {
    Point2D direction{};
    float cutoff{}, range{10}, nearRadius{2}, peripheral{.3f};

    static float smooth(float t) {
        t = std::clamp(t, 0.f, 1.f);
        return t * t * (3 - 2 * t);
    }
    float proximity(float distance) const {
        return nearRadius > 0 ? smooth((nearRadius - distance) / (.65f * nearRadius)) : 0;
    }
    float directionalExposure(Point2D delta, float distance, float proximityWeight) const {
        if (distance >= range) return 0;
        const float projection = direction.dot(delta);
        if (!proximityWeight && cutoff > -1 && projection <= (cutoff - .14f) * distance) return 0;
        const float cosine = projection / std::max(.001f, distance);
        const float cone = cutoff <= -1 ? 1 : smooth((cosine - cutoff + .14f) / .34f);
        return std::max(proximityWeight, cone) * smooth((range - distance) / (.38f * range));
    }
    float exposure(const Visibility2D& sight, Point2D delta, float distance, float proximityWeight) const {
        const float weight = directionalExposure(delta, distance, proximityWeight);
        return weight > 0 ? weight * sight.filtered(delta, .16f) : 0;
    }
};

}
