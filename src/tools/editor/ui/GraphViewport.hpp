#pragma once

#include "Surface.hpp"
#include <cmath>

namespace Editor {

// Pan lives in viewport pixels. Node positions stay in graph units, including
// while zooming. Round only at draw time or when committing a position.
struct GraphViewport {
    double x{}, y{}, scale{1};

    int pixel(double units) const { return int(std::lround(units * scale)); }
    int units(double pixels) const { return int(std::lround(pixels / scale)); }
    Box project(Box b) const {
        return {int(std::lround(x + b.x * scale)), int(std::lround(y + b.y * scale)),
                pixel(b.w), pixel(b.h)};
    }

    void zoomAt(double px, double py, double ticks) {
        const double next = std::clamp(scale * std::pow(1.12, ticks), .35, 2.);
        if (next == scale) return;
        x = px - (px - x) * (next / scale);
        y = py - (py - y) * (next / scale);
        scale = next;
    }

    void navigate(Box area, const Surface& ui) {
        if (!ui.hover(area)) return;
        const auto& input = ui.gestures;
        if (auto wheel = ui.zoomSteps(area); wheel && !input.shift)
            zoomAt(input.wheelX - area.x, input.wheelY - area.y, wheel);
        if (auto horizontal = ui.horizontal(area))
            x = std::clamp(x - horizontal * 12., -65536., 65536.);
    }
};
}
