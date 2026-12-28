#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Engine/PhysicsQueries.hpp>
#include <Alpha/Engine/PhysicsComponents.hpp>

namespace Alpha::Engine::Physics {

// Fraction of the attempted translation at first contact. The normal points
// away from the obstacle. Triangle is only populated for indexed surfaces.
struct SweepContact {
    float fraction{2}, penetration{};
    Vec3 normal{};
    unsigned triangle{~0u};
    explicit operator bool() const { return fraction <= 1; }
    void include(const SweepContact& other) {
        if (other.fraction < fraction || (other.fraction == fraction && other.penetration > penetration)) *this = other;
    }
};

namespace narrow {
using namespace query;
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 product(Vec3 a, Vec3 b) {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}
inline Vec3 unit(Vec3 a) {
    const auto n = length(a);
    return n > 1.e-8f ? mul(a, 1 / n) : Vec3{};
}

// Closest simplex for a support-mapped convex set (GJK distance). Evaluate
// simplex features in increasing dimension so a degenerate face falls back
// to its edges. All storage is constant, including for a large point cloud.
struct Simplex {
    Vec3 p[4]{};
    unsigned count{};

    Vec3 reduce() {
        float best = dot(p[0], p[0]);
        unsigned mask = 1;
        Vec3 closest = p[0];
        auto consider = [&](Vec3 q, unsigned bits) {
            const float d = dot(q, q);
            if (d < best) {
                best = d;
                mask = bits;
                closest = q;
            }
        };
        for (unsigned i = 0; i < count; ++i) {
            consider(p[i], 1u << i);
            for (unsigned j = 0; j < i; ++j) {
                const auto d = sub(p[j], p[i]);
                const float a = dot(d, d);
                const auto t = a > 1.e-18f ? -dot(p[i], d) / a : 0.f;
                if (t > 0 && t < 1) consider(add(p[i], mul(d, t)), (1u << i) | (1u << j));
                for (unsigned k = 0; k < j; ++k) {
                    const auto e = sub(p[k], p[i]);
                    const auto n = cross(d, e);
                    const auto area = dot(n, n);
                    if (!(area > 1.e-22f)) continue;
                    const float u = dot(cross(e, p[i]), n) / area;
                    const float v = dot(cross(p[i], d), n) / area;
                    if (u >= 0 && v >= 0 && u + v <= 1)
                        consider(mul(n, dot(p[i], n) / area), (1u << i) | (1u << j) | (1u << k));
                }
            }
        }
        if (count == 4) {
            const auto a = sub(p[1], p[0]), b = sub(p[2], p[0]), c = sub(p[3], p[0]);
            const float volume = dot(a, cross(b, c));
            if (std::abs(volume) > 1.e-18f) {
                const float x = -dot(p[0], cross(b, c)) / volume;
                const float y = -dot(p[0], cross(c, a)) / volume;
                const float z = -dot(p[0], cross(a, b)) / volume;
                if (x >= 0 && y >= 0 && z >= 0 && x + y + z <= 1) return {};
            }
        }
        unsigned active{};
        for (unsigned i = 0; i < count; ++i)
            if (mask & (1u << i)) p[active++] = p[i];
        count = active;
        return closest;
    }
};

template<class Support> Vec3 nearestSurface(Vec3 p, const Support& support) {
    Simplex simplex;
    Vec3 d = sub(p, support({1, 0, 0}));
    simplex.p[simplex.count++] = mul(d, -1);
    for (unsigned i = 0; i < 32; ++i) {
        const auto n2 = dot(d, d);
        if (n2 < 1.e-12f) break;
        const auto next = sub(support(d), p);
        if (n2 + dot(next, d) <= 1.e-6f * n2) break;
        simplex.p[simplex.count++] = next;
        d = mul(simplex.reduce(), -1);
        if (simplex.count == 4) break;
    }
    return d;
}

// Conservative advancement against a separating support plane. Never sample
// just the endpoints: even a zero-thickness sheet must stop a fast projectile.
template<class Support>
SweepContact advance(Vec3 from, Vec3 motion, float radius, const Support& support, Vec3 face = {}) {
    constexpr float epsilon = 1.e-5f;
    float fraction{};
    Vec3 previous{};
    for (unsigned i = 0; i < 32; ++i) {
        const auto p = add(from, mul(motion, fraction));
        const auto d = nearestSurface(p, support);
        auto n = unit(d);
        if (dot(d, d) < 1.e-10f) {
            n = previous;
            if (i == 0) {
                // Start inside the shape. Pick a valid exit plane without
                // allocating a polytope for EPA on memory-limited targets.
                float exit = 1.e30f;
                auto candidate = [&](Vec3 dir) {
                    if (dot(dir, dir) < .9f) return;
                    const float gap = dot(dir, sub(support(dir), from));
                    if (gap < exit) {
                        exit = gap;
                        n = dir;
                    }
                };
                candidate(face);
                candidate(mul(face, -1));
                candidate(unit(mul(motion, -1)));
                candidate({1, 0, 0});
                candidate({-1, 0, 0});
                candidate({0, 1, 0});
                candidate({0, -1, 0});
                candidate({0, 0, 1});
                candidate({0, 0, -1});
            }
        }
        const float gap = dot(n, sub(p, support(n))) - radius;
        const float approach = -dot(motion, n);
        if (gap <= epsilon) {
            if (fraction == 0 && gap >= -epsilon && approach <= 0) return {};
            return {fraction, std::max(0.f, -gap), n};
        }
        if (!(approach > 0)) return {};
        previous = n;
        fraction += gap / approach;
        if (!(fraction <= 1)) return {};
    }
    return {};
}

// The unrounded part of a rigid body in the obstacle's coordinate system.
// The sphere/capsule radius is added to the signed separation separately.
struct Core {
    Vec3 a{}, b{}, c{};
    Vec3 support(Vec3 d) const {
        auto side = [&](Vec3 axis) { return dot(axis, d) < 0 ? mul(axis, -1) : axis; };
        return add(side(a), add(side(b), side(c)));
    }
    static Core make(const Collider3D& body, const Levels::Basis& space) {
        const Levels::Basis basis(body.rotation);
        return {mul(space.local(basis.right), body.half.x), mul(space.local(basis.up), body.half.y),
                mul(space.local(basis.back), body.half.z)};
    }
};

inline SweepContact against(const Collider3D& body, Vec3 motion, const Collider3D& other) {
    const float radius = body.radius + other.radius + body.half.x + body.half.y + body.half.z + other.half.x +
                         other.half.y + other.half.z + 1.e-5f;
    const auto mid = add(sub(body.center, other.center), mul(motion, .5f));
    if (std::abs(mid.x) > radius + .5f * std::abs(motion.x) || std::abs(mid.y) > radius + .5f * std::abs(motion.y) ||
        std::abs(mid.z) > radius + .5f * std::abs(motion.z))
        return {};
    const Levels::Basis basis(other.rotation);
    auto a = Core::make(body, basis);
    auto b = Core{{other.half.x, 0, 0}, {0, other.half.y, 0}, {0, 0, other.half.z}};
    auto hit = advance(basis.local(sub(body.center, other.center)), basis.local(motion), body.radius + other.radius,
                       [&](Vec3 d) { return add(a.support(d), b.support(d)); });
    hit.normal = basis.world(hit.normal);
    return hit;
}
} // namespace narrow

// Non-owning geometry. Keep the asset alive until the query returns. Convex
// uses all source vertices as a support cloud, even on a concave visual model.
class CollisionGeometry {
    Model model_;
    Transform pose_;
    Levels::Basis frame_;

    Vec3 vertex(unsigned i) const {
        const auto& v = model_.vertices[i];
        return narrow::product({v.x, v.y, v.z}, pose_.scale);
    }

  public:
    explicit CollisionGeometry(Model model, Transform t = {}) : model_(model), pose_(t), frame_(t.rotation) {}
    bool valid(bool convex = false) const {
        if (model_.vertices.size() < 3 || !query::finite(pose_.position) || !query::finite(pose_.rotation) ||
            !query::finite(pose_.scale))
            return false;
        for (unsigned i = 0; i < model_.vertices.size(); ++i)
            if (!query::finite(vertex(i))) return false;
        if (convex) return true;
        if (model_.indices.size() < 3 || model_.indices.size() % 3) return false;
        for (auto i : model_.indices)
            if (i >= model_.vertices.size()) return false;
        return true;
    }

    SweepContact cast(const Collider3D& body, Vec3 delta, const ConvexCollider3D&) const {
        using namespace narrow;
        if (model_.vertices.size() < 3) return {};
        const auto core = Core::make(body, frame_);
        const auto support = [&](Vec3 d) {
            Vec3 point = vertex(0);
            float value = dot(point, d);
            for (unsigned i = 1; i < model_.vertices.size(); ++i) {
                const auto v = vertex(i);
                const float score = dot(v, d);
                if (score > value) {
                    value = score;
                    point = v;
                }
            }
            return add(point, core.support(d));
        };
        auto hit = advance(frame_.local(sub(body.center, pose_.position)), frame_.local(delta), body.radius, support);
        hit.normal = frame_.world(hit.normal);
        return hit;
    }

    SweepContact cast(const Collider3D& body, Vec3 delta, const MeshCollider3D& surface) const {
        using namespace narrow;
        const auto core = Core::make(body, frame_);
        const auto from = frame_.local(sub(body.center, pose_.position)), motion = frame_.local(delta);
        const auto mid = add(from, mul(motion, .5f));
        const float radius = body.radius + body.half.x + body.half.y + body.half.z + 1.e-5f;
        SweepContact best;
        const auto& indices = model_.indices;
        for (unsigned i = 0; i + 2 < indices.size(); i += 3) {
            if (std::max({indices[i], indices[i + 1], indices[i + 2]}) >= model_.vertices.size()) return {};
            const auto a = vertex(indices[i]), b = vertex(indices[i + 1]), c = vertex(indices[i + 2]);
            auto outside = [&](float x, float y, float z, float p, float d) {
                const float h = radius + std::abs(d) * .5f;
                return p + h < std::min({x, y, z}) || p - h > std::max({x, y, z});
            };
            if (outside(a.x, b.x, c.x, mid.x, motion.x) || outside(a.y, b.y, c.y, mid.y, motion.y) ||
                outside(a.z, b.z, c.z, mid.z, motion.z))
                continue;
            const auto n = unit(cross(sub(b, a), sub(c, a)));
            if (dot(n, n) < .9f || (!surface.twoSided && dot(n, sub(from, a)) < 0)) continue;
            auto support = [&](Vec3 d) {
                auto point = dot(a, d) > dot(b, d) ? a : b;
                if (dot(c, d) > dot(point, d)) point = c;
                return add(point, core.support(d));
            };
            auto hit = advance(from, motion, body.radius, support, n);
            hit.triangle = i / 3;
            best.include(hit);
        }
        best.normal = frame_.world(best.normal);
        return best;
    }
};
} // namespace Alpha::Engine::Physics
