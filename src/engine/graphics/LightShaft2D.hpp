#pragma once

#include <Alpha/Engine/Point2D.hpp>

namespace Alpha::Engine {
struct LightShaft2D {
    Point2D origin;
    float slope, drop, halfWidth, intensity;
    unsigned color;
    float apertureHeight{};
    unsigned short section{}, sections{1};

    float sectionHeight() const { return apertureHeight / sections; }
    float sectionBase() const {
        return (slope < 0 ? sections - 1 - section : section) * sectionHeight();
    }

    bool valid() const {
        return section < sections && apertureHeight >= 0 && std::isfinite(apertureHeight) &&
               drop > 0 && halfWidth > 0 && intensity >= 0 &&
               std::isfinite(origin.x + slope * drop) && std::isfinite(origin.y - drop) &&
               std::isfinite(halfWidth + intensity);
    }
};
}
