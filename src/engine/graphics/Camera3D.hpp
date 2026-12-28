#pragma once

namespace Alpha::Engine {

struct CameraView {
    static constexpr auto type = "Alpha.CameraView.v1";
    unsigned channel{};
    unsigned mask = ~0u;
};

struct RenderMask {
    static constexpr auto type = "Alpha.RenderMask.v1";
    unsigned bits = 1;
};

struct Camera3D {
    static constexpr auto type = "Alpha.Camera3D.v1";
    static constexpr bool validFov(double degrees) { return degrees >= 1 && degrees <= 179; }
    float verticalFov = 60.f;
    int priority = 0;
};

}
