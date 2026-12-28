#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Basis.hpp>
#include <cmath>
#include <utility>

namespace Alpha::Engine::Levels {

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
