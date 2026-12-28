#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <cmath>

namespace Alpha::Engine::Levels {
struct Basis {
    static constexpr float rad = .01745329252f;
    Vec3 right, up, back;
    explicit Basis(Vec3 degrees) {
        const float sx = std::sin(degrees.x * rad), cx = std::cos(degrees.x * rad);
        const float sy = std::sin(degrees.y * rad), cy = std::cos(degrees.y * rad);
        const float sz = std::sin(degrees.z * rad), cz = std::cos(degrees.z * rad);
        right = {cz * cy, sz * cy, -sy};
        up = {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx};
        back = {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx};
    }
    Vec3 shift(Vec3 p, float x, float y, float z) const {
        return {p.x + x * right.x + y * up.x + z * back.x, p.y + x * right.y + y * up.y + z * back.y,
                p.z + x * right.z + y * up.z + z * back.z};
    }
    Vec3 local(Vec3 p) const {
        auto dot = [&](Vec3 v) { return p.x * v.x + p.y * v.y + p.z * v.z; };
        return {dot(right), dot(up), dot(back)};
    }
    Vec3 world(Vec3 p) const { return shift({}, p.x, p.y, p.z); }
    Vec3 angles() const {
        const float c = std::sqrt(right.x * right.x + right.y * right.y);
        return {(c > 1e-6f ? std::atan2(up.z, back.z) : std::atan2(-back.y, up.y)) / rad,
                std::atan2(-right.z, c) / rad, c > 1e-6f ? std::atan2(right.y, right.x) / rad : 0.f};
    }
};
}
