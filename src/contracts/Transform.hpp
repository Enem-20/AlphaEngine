#pragma once

namespace Alpha::Engine {

struct Vec3 {
    float x{}, y{}, z{};
};
struct Transform {
    Vec3 position;
    Vec3 rotation;
    Vec3 scale{1, 1, 1};
};

}
