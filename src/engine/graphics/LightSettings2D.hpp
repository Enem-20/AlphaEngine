#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <array>

namespace Alpha::Engine {
struct Occluder2D {
    Point2D centre, half;
    bool operator==(const Occluder2D&) const = default;
};

struct PointShadow2D {
    float opacity{.95f}, emitterRadius{.14f};
    bool operator==(const PointShadow2D&) const = default;
};

struct StaticLightShadows2D {
    PointShadow2D points;
    float shaftSpread{.07f};
    bool operator==(const StaticLightShadows2D&) const = default;
};

struct LightSettings2D {
    StaticLightShadows2D staticShadows;
    PointShadow2D lanternShadow{.95f, .18f};
    std::array<float, 3> lanternColor{1, .65f, .32f};
    float lanternRadius{4.1f}, lanternInner{.6f};
    bool operator==(const LightSettings2D&) const = default;
};
}
