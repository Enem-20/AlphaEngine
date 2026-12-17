#pragma once

namespace Alpha::Engine {

struct Camera3D {
    static constexpr auto type = "Alpha.Camera3D.v1";
    float verticalFov = 60.f;
    int priority = 0;
};

}
