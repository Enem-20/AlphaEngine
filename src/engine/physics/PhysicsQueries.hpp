#pragma once

#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Basis.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>
#include <algorithm>
#include <cstdint>
#include <span>
#include <type_traits>

namespace Alpha::Engine::Physics {
template <unsigned D> using QueryPoint = std::conditional_t<D == 2, Point2D, Vec3>;

struct QueryFilter {
    unsigned mask{~0u};
    std::uint64_t ignore{};
};

// A rounded box in local coordinates. A capsule is a line segment plus a radius.
template <unsigned D> struct Collider {
    static_assert(D == 2 || D == 3);
    using Point = QueryPoint<D>;
    Point center{}, half{};
    float radius{};
    std::uint64_t id{};
    unsigned layer{1};
    Vec3 rotation{};

    static Collider box(Point center, Point half, std::uint64_t id = 0) { return {center, half, 0, id}; }
    static Collider sphere(Point center, float radius, std::uint64_t id = 0) { return {center, {}, radius, id}; }
    static Collider capsule(Point center, float radius, float height, std::uint64_t id = 0) {
        auto shape = sphere(center, radius, id);
        shape.half.y = std::max(0.f, height * .5f - radius);
        return shape;
    }
    SpatialBounds bounds() const;

    // Capture a scene body in world units (canvas pixels in 2D). Refresh after physics moves it.
    bool capture(const auto& object, unsigned layers = 1) {
        if (!object.active()) return false;
        const auto& t = object.transform();
        if constexpr (D == 2) {
            auto* body = object.template getComponent<RigidBody2D>();
            if (!body) return false;
            const auto* rect = object.template getComponent<Rectangle>();
            const auto size = ColliderSize::forObject(object, {rect ? rect->width : 1, rect ? rect->height : 1, 1});
            const float x = size.x * .5f, y = size.y * .5f;
            const float r = body->circle || body->capsule ? std::min(x, y) : 0.f;
            *this = {{t.position.x, t.position.y}, body->circle ? Point{} : Point{x - r, y - r}, r, object.id(), layers,
                     {0, 0, t.rotation.z}};
        } else {
            auto* body = object.template getComponent<RigidBody3D>();
            if (!body) return false;
            const auto extent = [](float n) { return std::max(.005f, .5f * std::abs(n)); };
            const auto size = ColliderSize::forObject(object, t.scale);
            const Point h{extent(size.x), extent(size.y), extent(size.z)};
            const float r = std::min({h.x, h.y, h.z});
            *this = body->sphere    ? sphere(t.position, r, object.id())
                    : body->capsule ? capsule(t.position, r, 2 * h.y, object.id())
                                    : box(t.position, h, object.id());
            rotation = t.rotation;
            layer = layers;
        }
        return true;
    }
};
using Collider2D = Collider<2>;
using Collider3D = Collider<3>;

template <unsigned D> struct QueryHit {
    static constexpr unsigned none = ~0u;
    unsigned index{none};
    std::uint64_t id{};
    QueryPoint<D> point{}, normal{};
    float distance{}, penetration{};
    explicit operator bool() const { return index != none; }
};

namespace query {
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 mul(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }
inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Vec3 space(Point2D p) { return {p.x, p.y, 0}; }
inline Vec3 space(Vec3 p) { return p; }
template <unsigned D> QueryPoint<D> point(Vec3 v) {
    if constexpr (D == 2)
        return {v.x, v.y};
    else
        return v;
}

struct Separation {
    Vec3 normal, surface;
    float gap;
};

// Minimise squared distance from the query's axis segment to the local box.
// Each crossed slab changes the active axes of a quadratic. At most 7 intervals.
template <unsigned D> inline Vec3 nearest(Vec3 p, Vec3 axis, Vec3 half) {
    if (!axis.x && !axis.z) {
        p.y -= std::clamp(p.y, -std::abs(axis.y), std::abs(axis.y));
        return p;
    }
    const float at[]{p.x, p.y, p.z}, step[]{axis.x, axis.y, axis.z}, h[]{half.x, half.y, half.z};
    float lo = -1;
    for (unsigned pass = 0; pass <= 2 * D; ++pass) {
        float hi = 1;
        for (unsigned i = 0; i < D; ++i)
            if (step[i])
                for (float face : {-h[i], h[i]}) {
                    const float t = (face - at[i]) / step[i];
                    if (t > lo && t < hi) hi = t;
                }
        float a = 0, b = 0;
        for (unsigned i = 0; i < D; ++i) {
            const float mid = at[i] + step[i] * ((lo + hi) * .5f);
            if (std::abs(mid) <= h[i]) continue;
            a += step[i] * step[i];
            b += step[i] * (at[i] + (mid > 0 ? -h[i] : h[i]));
        }
        if (!a || a * hi + b >= 0 || hi >= 1) return add(p, mul(axis, a ? std::clamp(-b / a, lo, hi) : lo));
        lo = hi;
    }
    return p;
}

template <unsigned D> inline Separation separate(Vec3 center, Vec3 axis, Vec3 half, float rounding, float radius) {
    const auto p = nearest<D>(center, axis, half);
    const Vec3 closest{std::clamp(p.x, -half.x, half.x), std::clamp(p.y, -half.y, half.y),
                       std::clamp(p.z, -half.z, half.z)};
    const auto d = sub(p, closest);
    const float len = length(d);
    if (len > 1.e-6f) {
        auto n = mul(d, 1 / len);
        return {n, add(closest, mul(n, rounding)), len - rounding - radius};
    }
    // Inside the core, choose the shortest exit including the swept half-segment.
    float depth = half.x + std::abs(axis.x) - std::abs(center.x);
    Vec3 n{center.x >= 0 ? 1.f : -1.f, 0, 0};
    auto consider = [&](float dist, Vec3 direction) {
        if (dist < depth) {
            n = direction;
            depth = dist;
        }
    };
    consider(half.y + std::abs(axis.y) - std::abs(center.y), {0, center.y >= 0 ? 1.f : -1.f, 0});
    if constexpr (D == 3) consider(half.z + std::abs(axis.z) - std::abs(center.z), {0, 0, center.z >= 0 ? 1.f : -1.f});
    return {n, add(closest, mul(n, rounding + depth)), -depth - rounding - radius};
}
} // namespace query

template <unsigned D> SpatialBounds Collider<D>::bounds() const {
    using namespace query;
    const auto h = space(half);
    if (!(h.x >= 0 && h.y >= 0 && h.z >= 0 && radius >= 0)) return {{1, 0, 0}, {}};
    const Levels::Basis basis(rotation);
    auto extent = [&](float Vec3::* axis) {
        return std::abs(basis.right.*axis) * h.x + std::abs(basis.up.*axis) * h.y + std::abs(basis.back.*axis) * h.z +
               radius;
    };
    return SpatialBounds::around(space(center), {extent(&Vec3::x), extent(&Vec3::y), D == 2 ? 0.f : extent(&Vec3::z)});
}

// Non-owning snapshot. The plain queries retain a zero-storage linear path.
template <unsigned D, bool Indexed = false> class PhysicsQueries {
  public:
    using Point = QueryPoint<D>;
    using Shape = Collider<D>;
    using Hit = QueryHit<D>;

  private:
    std::span<const Shape> colliders_;
    struct Linear {};
    struct Accelerated {
        SpatialIndex index;
        unsigned generation{};
    };
    [[no_unique_address]] std::conditional_t<Indexed, Accelerated, Linear> search_;
    static constexpr float tolerance = 1.e-5f;
    template <class Visit> void sweep(Point start, Point delta, float radius, float segment, QueryFilter filter,
                                      bool blockingOnly, Visit visit) const {
        using namespace query;
        const Vec3 origin = space(start), motion = space(delta);
        const float distance = length(motion);
        if (!(radius >= 0 && segment >= 0 && finite(origin) && std::isfinite(distance) && std::isfinite(radius) &&
              std::isfinite(segment)))
            return;
        const Vec3 mid = add(origin, mul(motion, .5f));
        const Vec3 reach{std::abs(motion.x) * .5f + radius + tolerance,
                         std::abs(motion.y) * .5f + radius + segment + tolerance,
                         std::abs(motion.z) * .5f + radius + tolerance};
        const Vec3 direction = distance > 0 ? mul(motion, 1 / distance) : Vec3{};
        float limit = distance;
        auto test = [&](unsigned i) {
            const auto& shape = colliders_[i];
            if (!(shape.layer & filter.mask) || (filter.ignore && shape.id == filter.ignore)) return;
            const Vec3 half = space(shape.half);
            if (!(half.x >= 0 && half.y >= 0 && half.z >= 0 && shape.radius >= 0 && finite(half) &&
                  finite(space(shape.center)) && finite(shape.rotation) && std::isfinite(shape.radius)))
                return;
            // Reject distant shapes before evaluating rotations and distances.
            const Vec3 away = sub(space(shape.center), mid);
            const float bound = half.x + half.y + half.z + shape.radius;
            if (std::abs(away.x) > reach.x + bound || std::abs(away.y) > reach.y + bound ||
                std::abs(away.z) > reach.z + bound)
                return;
            const Levels::Basis basis(shape.rotation);
            const Vec3 p = basis.local(sub(origin, space(shape.center)));
            const Vec3 axis = mul(basis.local({0, 1, 0}), segment);
            const Vec3 dir = basis.local(direction);
            float t = 0;
            // Conservative advancement by projected distance to a separating plane.
            for (int j = 0; j < 24; ++j) {
                const auto s = separate<D>(add(p, mul(dir, t)), axis, half, shape.radius, radius);
                const float approach = -dot(dir, s.normal);
                if (s.gap <= tolerance) {
                    if (blockingOnly && approach <= tolerance && s.gap >= -tolerance) break;
                    const auto world = add(space(shape.center), basis.world(s.surface));
                    if (visit(Hit{i, shape.id, point<D>(world), point<D>(basis.world(s.normal)), t,
                                  std::max(0.f, -s.gap)}))
                        limit = std::min(limit, t);
                    break;
                }
                if (!(approach > 0)) break;
                t += s.gap / approach;
                if (t > limit + tolerance) break;
            }
        };
        if constexpr (Indexed) {
            if (indexed()) {
                auto area = SpatialBounds::around(mid, reach);
                if constexpr (D == 2) area.min.z = area.max.z = 0;
                if (area.valid()) {
                    const float r = radius + tolerance;
                    const SpatialRay ray(origin, motion, 1, {r, r + segment, r});
                    search_.index.queryIf(area, ray, test, filter.mask);
                    return;
                }
            }
        }
        for (unsigned i = 0; i < colliders_.size(); ++i)
            test(i);
    }

  public:
    explicit PhysicsQueries(std::span<const Shape> colliders)
        requires(!Indexed)
        : colliders_(colliders) {}
    PhysicsQueries(std::span<const Shape> colliders, SpatialIndex storage, auto&& dynamic, float cellSize = 4)
        requires Indexed
        : colliders_(colliders), search_{storage} {
        rebuild(dynamic, cellSize);
    }
    bool indexed() const
        requires Indexed
    {
        return !search_.index.empty() && search_.generation == search_.index.generation();
    }
    bool rebuild(auto&& dynamic, float cellSize = 4)
        requires Indexed
    {
        auto& index = search_.index;
        const bool ok = index.build(
            unsigned(colliders_.size()),
            [&](unsigned i) { return SpatialItem{colliders_[i].bounds(), i, colliders_[i].layer, bool(dynamic(i))}; },
            cellSize);
        search_.generation = index.generation();
        return ok;
    }
    // Refresh after moving a dynamic collider. A failed refresh (e.g. a
    // moved static body) falls back to the live span until the next rebuild.
    bool refresh(unsigned i)
        requires Indexed
    {
        if (!indexed()) return false;
        if (i < colliders_.size() && search_.index.update(i, colliders_[i].bounds(), colliders_[i].layer)) return true;
        search_.index.clear();
        return false;
    }
    Hit capsuleCast(Point start, Point delta, float radius, float height, QueryFilter filter = {},
                    bool blockingOnly = false) const {
        if (!(height >= 0 && std::isfinite(height))) return {};
        Hit best;
        sweep(start, delta, radius, std::max(0.f, height * .5f - radius), filter, blockingOnly, [&](Hit h) {
            if (!best || h.distance < best.distance ||
                (h.distance == best.distance && (h.penetration > best.penetration ||
                    (h.penetration == best.penetration && h.index < best.index))))
                best = h;
            return true;
        });
        return best;
    }
    Hit sphereCast(Point start, Point delta, float radius, QueryFilter filter = {}) const {
        return capsuleCast(start, delta, radius, 0, filter);
    }
    Hit raycast(Point start, Point delta, QueryFilter filter = {}) const { return sphereCast(start, delta, 0, filter); }
    unsigned overlap(Point center, float radius, std::span<Hit> out = {}, QueryFilter filter = {}) const {
        unsigned count = 0;
        auto earlier = [](const Hit& a, const Hit& b) { return a.index < b.index; };
        sweep(center, {}, radius, 0, filter, false, [&](Hit h) {
            // Preserve the existing ascending collider order even with a
            // truncated caller buffer and a different traversal order.
            if constexpr (Indexed) {
                if (count < out.size()) {
                    out[count] = h;
                    std::push_heap(out.begin(), out.begin() + count + 1, earlier);
                } else if (!out.empty() && earlier(h, out.front())) {
                    std::pop_heap(out.begin(), out.end(), earlier);
                    out.back() = h;
                    std::push_heap(out.begin(), out.end(), earlier);
                }
            } else if (count < out.size())
                out[count] = h;
            ++count;
            return false;
        });
        if constexpr (Indexed)
            std::sort_heap(out.begin(), out.begin() + std::min<std::size_t>(count, out.size()), earlier);
        return count;
    }
};
using Queries2D = PhysicsQueries<2>;
using Queries3D = PhysicsQueries<3>;
using IndexedQueries2D = PhysicsQueries<2, true>;
using IndexedQueries3D = PhysicsQueries<3, true>;
} // namespace Alpha::Engine::Physics
