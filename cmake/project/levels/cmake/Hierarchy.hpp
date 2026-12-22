#pragma once

#include <Alpha/Engine/Game.hpp>
#include <cmath>
#include <utility>

namespace Gameplay::Layout {
using namespace Alpha::Engine;

inline bool hierarchyOrder(int count, auto&& parent, auto& marks, auto& order) {
    for (int i = 0; i < count; ++i)
        marks[i] = 0;
    int used = 0;
    for (int i = 0; i < count; ++i) {
        int n = i, begin = used;
        while (n != -1) {
            if (n < 0 || n >= count || marks[n] == 1)
                return false;
            if (marks[n] == 2)
                break;
            marks[n] = 1;
            order[used++] = n;
            n = parent(n);
        }
        for (int k = begin; k < used; ++k)
            marks[order[k]] = 2;
        for (int k = begin, r = used - 1; k < r; ++k, --r)
            std::swap(order[k], order[r]);
    }
    return true;
}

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

inline bool same(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}
inline bool same(const Transform& a, const Transform& b) {
    return same(a.position, b.position) && same(a.rotation, b.rotation) && same(a.scale, b.scale);
}
inline void follow(Transform& child, const Transform& before, const Transform& after) {
    auto& p = child.position;
    const auto a = before.position, b = after.position;
    const bool rotated = !same(before.rotation, after.rotation);
    if (!rotated && same(before.scale, after.scale)) {
        p.x += b.x - a.x;
        p.y += b.y - a.y;
        p.z += b.z - a.z;
        return;
    }
    const Basis from(before.rotation), to(after.rotation);
    Vec3 v = from.local({p.x - a.x, p.y - a.y, p.z - a.z});
    auto ratio = [](float a, float b) { return a == 0.f ? 1.f : b / a; };
    float x = ratio(before.scale.x, after.scale.x), y = ratio(before.scale.y, after.scale.y),
          z = ratio(before.scale.z, after.scale.z);
    p = to.shift(b, v.x * x, v.y * y, v.z * z);
    child.scale = {child.scale.x * x, child.scale.y * y, child.scale.z * z};
    if (rotated) {
        Basis r(child.rotation);
        r.right = to.world(from.local(r.right));
        r.up = to.world(from.local(r.up));
        r.back = to.world(from.local(r.back));
        child.rotation = r.angles();
    }
}
}
