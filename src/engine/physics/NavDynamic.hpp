#pragma once

#include <Alpha/Engine/PhysicsQueries.hpp>

namespace Alpha::Engine::Physics {

// Authored in world coordinates at foot level, as for patrol points. The
// owner is a switch, so opening a door never moves either socket with it.
struct NavLink {
    static constexpr auto type = "Alpha.NavLink.v1";
    enum Kind : unsigned { Door, Ladder, Jump, Lift };
    Vec3 from{}, to{1, 0, 0};
    unsigned kind{Door};
    float duration{1}, arc{1}, wait{};
    bool enabled{true}, bidirectional{true};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("kind", v.kind);
        visit("x1", v.from.x); visit("y1", v.from.y); visit("z1", v.from.z);
        visit("x2", v.to.x); visit("y2", v.to.y); visit("z2", v.to.z);
        visit("duration", v.duration);
        visit("arc", v.arc);
        visit("wait", v.wait);
        visit("enabled", v.enabled);
        visit("bidirectional", v.bidirectional);
    }
    static constexpr void editorChoices(auto choice) {
        choice("kind", Door, "Door");
        choice("kind", Ladder, "Ladder");
        choice("kind", Jump, "Jump");
        choice("kind", Lift, "Lift");
    }

    bool valid() const {
        const auto d = query::length(query::sub(to, from));
        return kind <= Lift && d > .0001f && duration > 0 && arc >= 0 && wait >= 0 &&
               std::isfinite(d + duration + arc + wait) && query::finite(position(.5f));
    }
    Vec3 position(float t) const {
        if (t <= 0) return from;
        if (t >= 1) return to;
        if (kind == Lift) t = t * t * (3 - 2 * t);
        auto point = query::add(from, query::mul(query::sub(to, from), t));
        if (kind == Jump) point.y += 4 * t * (1 - t) * arc;
        return point;
    }
    bool clear(auto&& test, float start = 0, float finish = 1) const {
        auto a = position(start);
        if (kind == Jump)
            for (unsigned i = 1; i < 12; ++i) {
                const auto t = float(i) / 12;
                if (t <= start || t >= finish) continue;
                auto b = position(t);
                if (!test(a, b)) return false;
                a = b;
            }
        return test(a, position(finish));
    }
    NavLink oriented(bool reverse) const {
        auto copy = *this;
        if (reverse) std::swap(copy.from, copy.to);
        return copy;
    }
    bool operator==(const NavLink& v) const {
        return from.x == v.from.x && from.y == v.from.y && from.z == v.from.z &&
               to.x == v.to.x && to.y == v.to.y && to.z == v.to.z && kind == v.kind &&
               duration == v.duration && arc == v.arc && wait == v.wait &&
               enabled == v.enabled && bidirectional == v.bidirectional;
    }
};

// A moving solid excludes navigation at foot level even when no physics body
// exists. The box follows the owner's transform and optional ColliderSize.
struct NavObstacle {
    static constexpr auto type = "Alpha.NavObstacle.v1";
    float radius{}, height{1.8f};
    bool enabled{true};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("radius", v.radius);
        visit("height", v.height);
        visit("enabled", v.enabled);
    }
    bool valid() const { return radius >= 0 && height >= 0 && std::isfinite(radius + height); }
    SpatialBounds bounds(const auto& object) const {
        const auto& pose = object.transform();
        const auto size = ColliderSize::forObject(object, pose.scale);
        auto box = Collider3D::box(pose.position, {.5f * std::abs(size.x), .5f * std::abs(size.y), .5f * std::abs(size.z)});
        box.rotation = pose.rotation;
        const auto r = box.rotation;
        auto region = r.x || r.y || r.z ? box.bounds() : SpatialBounds::around(box.center, box.half);
        region.min = query::sub(region.min, {radius, height, radius});
        region.max = query::add(region.max, {radius, 0, radius});
        return region;
    }
};

} // namespace Alpha::Engine::Physics
