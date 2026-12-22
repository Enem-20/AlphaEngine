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
    float fraction(Point2D delta) const {
        int dx = coordinate(delta.x), dy = coordinate(delta.y);
        int ax = std::abs(dx), ay = std::abs(dy);
        int fraction = 16384;
        for (unsigned i = 0; i < count_; ++i) {
            auto& box = boxes_[i];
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
        return FixedMath::toFloat<14>(fraction);
    }
    bool sees(Point2D target, Point2D direction, float cutoff, float range, float nearRadius) const {
        auto delta = target - origin;
        float distance = delta.length();
        return distance <= range && (distance <= nearRadius || direction.dot(delta) >= distance * cutoff) &&
               fraction(delta) == 1.f;
    }
};
}
