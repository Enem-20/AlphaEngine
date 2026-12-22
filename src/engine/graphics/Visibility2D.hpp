#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>
#include <array>
#include <span>

namespace Alpha::Engine {
struct Occluder2D {
    Point2D centre, half;
};

class Visibility2D {
    static constexpr int side = 128;
    std::array<float, side * 4> limits_{};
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
    static int sector(Point2D p) {
        float x = std::abs(p.x), y = std::abs(p.y);
        if (x + y == 0)
            return 0;
        auto slot = [](float t) { return std::clamp(int((t + 1) * (side / 2)), 0, side - 1); };
        if (x >= y)
            return (p.x > 0 ? 0 : 2 * side) + slot(p.y / p.x);
        return (p.y > 0 ? side : 3 * side) + slot(-p.x / p.y);
    }

  public:
    Point2D origin{};
    void cast(Point2D source, std::span<const Occluder2D> geometry, float range) {
        origin = source;
        limits_.fill(range);
        for (auto box : geometry) {
            auto delta = box.centre - source;
            auto lo = delta - box.half, hi = delta + box.half;
            if (lo.x > range || lo.y > range || hi.x < -range || hi.y < -range)
                continue;
            if (lo.x <= 0 && hi.x >= 0 && lo.y <= 0 && hi.y >= 0)
                continue;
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
                if (t >= 0 && t <= std::min(std::max(x0, x1), std::max(y0, y1)))
                    limits_[i] = std::min(limits_[i], t);
            }
        }
    }
    float clear(Point2D delta, float softness = .25f) const {
        float gap = limits_[sector(delta)] - std::max(std::abs(delta.x), std::abs(delta.y));
        return std::clamp(1 + gap / std::max(.001f, softness), 0.f, 1.f);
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
};

}
