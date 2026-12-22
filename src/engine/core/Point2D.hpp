#pragma once

#include <cmath>

namespace Alpha::Engine {
struct Point2D {
    float x{}, y{};
    bool operator==(const Point2D&) const = default;
    Point2D operator+(Point2D b) const { return {x + b.x, y + b.y}; }
    Point2D operator-(Point2D b) const { return {x - b.x, y - b.y}; }
    Point2D operator*(float k) const { return {x * k, y * k}; }
    Point2D lerp(Point2D target, float weight) const { return *this + (target - *this) * weight; }
    float dot(Point2D b) const { return x * b.x + y * b.y; }
    float length() const { return std::sqrt(dot(*this)); }
    Point2D limit(float cap) const {
        float d = length();
        return d > cap && d > 0 ? *this * (cap / d) : *this;
    }
};

}
