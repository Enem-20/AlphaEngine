#pragma once

#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>

namespace Alpha::Engine {
template<unsigned Capacity>
class FixedVisibility2D {
    struct Box { int left, right, bottom, top; };
    Box boxes_[Capacity]{};
    unsigned count_{};
    int x_{}, y_{};
    static int coordinate(float f) {
        return std::clamp(FixedMath::fromFloat<7>(f), -32767, 32767);
    }

  public:
    Point2D origin{};
    void clear() { count_ = 0; }
    bool add(Point2D centre, Point2D half) {
        if (count_ >= Capacity || half.x < 0 || half.y < 0) return false;
        boxes_[count_++] = {coordinate(centre.x - half.x), coordinate(centre.x + half.x),
                            coordinate(centre.y - half.y), coordinate(centre.y + half.y)};
        return true;
    }
    void move(Point2D source) {
        origin = source;
        x_ = coordinate(source.x);
        y_ = coordinate(source.y);
    }
  private:
    int fraction14(int dx, int dy, unsigned count, auto boxAt) const {
        int ax = std::abs(dx), ay = std::abs(dy);
        int fraction = 16384;
        for (unsigned i = 0; i < count; ++i) {
            const auto& box = boxAt(i);
            int nearX = dx < 0 ? x_ - box.right : box.left - x_;
            int farX = dx < 0 ? x_ - box.left : box.right - x_;
            if (nearX > ax || farX < 0) continue;
            int nearY = dy < 0 ? y_ - box.top : box.bottom - y_;
            int farY = dy < 0 ? y_ - box.bottom : box.top - y_;
            if (nearY > ay || farY < 0 || (nearX <= 0 && nearY <= 0)) continue;
            if (nearX * ay > farY * ax || nearY * ax > farX * ay) continue;
            int t = nearX > 0 && nearX * ay >= nearY * ax ? nearX * 16384 / ax : nearY * 16384 / ay;
            fraction = std::min(fraction, t);
        }
        return fraction;
    }
  public:
    struct Delta { short x, y; };
    template<unsigned N>
    void fractions14(const Delta (&rays)[N], int (&output)[N]) const {
        Box bounds{};
        for (auto ray : rays) {
            bounds.left = std::min(bounds.left, int(ray.x));
            bounds.right = std::max(bounds.right, int(ray.x));
            bounds.bottom = std::min(bounds.bottom, int(ray.y));
            bounds.top = std::max(bounds.top, int(ray.y));
        }
        const Box* nearby[Capacity];
        unsigned count = 0;
        for (unsigned i = 0; i < count_; ++i) {
            const auto& b = boxes_[i];
            if (b.left <= x_ + bounds.right && b.right >= x_ + bounds.left &&
                b.bottom <= y_ + bounds.top && b.top >= y_ + bounds.bottom)
                nearby[count++] = &b;
        }
        for (unsigned i = 0; i < N; ++i)
            output[i] = fraction14(rays[i].x, rays[i].y, count, [&](unsigned j) -> const Box& { return *nearby[j]; });
    }
    float fraction(Point2D delta) const {
        return FixedMath::toFloat<14>(fraction14(coordinate(delta.x), coordinate(delta.y), count_,
            [&](unsigned i) -> const Box& { return boxes_[i]; }));
    }
    bool sees(Point2D target, Point2D direction, float cutoff, float range, float nearRadius) const {
        auto delta = target - origin;
        float distance = delta.length();
        return distance <= range && (distance <= nearRadius || direction.dot(delta) >= distance * cutoff) &&
               fraction(delta) == 1.f;
    }
};
}
