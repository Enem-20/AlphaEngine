#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Engine/PhysicsQueries.hpp>
#include <Alpha/Engine/PhysicsComponents.hpp>
#include <Alpha/Engine/CollisionIndex.hpp>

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

// Closest point in the triangle's vertex, edge or face Voronoi region.
// The caller has already discarded degenerate triangles.
inline Vec3 closestTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const auto ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const auto bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0 && d1 > d3) return add(a, mul(ab, d1 / (d1 - d3)));
    const auto cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0 && d2 > d6) return add(a, mul(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    const float u = d4 - d3, v = d5 - d6;
    if (va <= 0 && u >= 0 && v >= 0 && u + v > 0) return add(b, mul(sub(c, b), u / (u + v)));
    const float area = va + vb + vc;
    return area > 0 ? add(a, add(mul(ab, vb / area), mul(ac, vc / area))) : a;
}

// The closest point defines a separating plane directly for a sphere.
// Re-evaluate it after advancing so glancing contacts can cross features.
inline SweepContact sweepSphere(Vec3 from, Vec3 motion, float radius, Vec3 a, Vec3 b, Vec3 c, Vec3 face) {
    constexpr float epsilon = 1.e-5f;
    Vec3 normal = face;
    float fraction{};
    for (unsigned i = 0; i < 32; ++i) {
        const auto p = i ? add(from, mul(motion, fraction)) : from;
        const auto offset = sub(p, closestTriangle(p, a, b, c));
        const float distance = length(offset);
        if (distance > epsilon) normal = mul(offset, 1.f / distance);
        const float gap = distance - radius, approach = -dot(motion, normal);
        if (gap <= epsilon) {
            if (!i && gap >= -epsilon && approach <= 0) return {};
            return {fraction, std::max(0.f, -gap), normal};
        }
        if (!(approach > 0)) return {};
        fraction += gap / approach;
        if (!(fraction <= 1)) return {};
    }
    return {};
}

// Both triangles in a horizontal height-field cell share a support plane.
// If the sphere touches that plane *inside* the cell it cannot have hit an
// edge sooner. A glancing hit outside still needs the full feature sweep.
[[gnu::noinline]] inline bool flatCell(const Model& model, unsigned i, Vec3 scale, Vec3 from, Vec3 motion,
                                      float radius, bool twoSided, SweepContact& best) {
    const auto* q = model.indices.data() + i;
    const auto& a = model.vertices[q[0]];
    const auto& d = model.vertices[q[5]];
    if (a.y != d.y || a.y != model.vertices[q[1]].y || a.y != model.vertices[q[2]].y) return false;
    const float y = from.y - a.y * scale.y;
    const float distance = std::abs(y), gap = distance - radius;
    const float side = y < 0 ? -1.f : 1.f;
    constexpr float epsilon = 1.e-5f;
    if (distance <= epsilon) return false;
    if (!twoSided && ((scale.x < 0) != (scale.z < 0)) != (y < 0)) return true;
    const float approach = -motion.y * side;
    if (gap > epsilon && approach < gap) return true;
    if (gap >= -epsilon && approach <= 0) return false;
    const float t = gap > epsilon ? gap / approach : 0.f;
    const float dx = (d.x - a.x) * scale.x, dz = (d.z - a.z) * scale.z;
    if (!(std::abs(dx * dz) > 1.e-8f)) return false;
    const float u = (from.x + motion.x * t - a.x * scale.x) / dx;
    const float v = (from.z + motion.z * t - a.z * scale.z) / dz;
    if (u < 0 || u > 1 || v < 0 || v > 1) return false;
    best.include({t, std::max(0.f, -gap), {0, side, 0}, i / 3 + unsigned(u + v > 1)});
    return true;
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

// Non-owning geometry. Keep the asset and the optional index alive and
// unchanged while querying. Convex uses all vertices as a support cloud.
class CollisionGeometry {
    Model model_;
    Transform pose_;
    Levels::Basis frame_;
    const CollisionIndex* index_{};

    Vec3 vertex(unsigned i) const {
        const auto& v = model_.vertices[i];
        return narrow::product({v.x, v.y, v.z}, pose_.scale);
    }

  public:
    explicit CollisionGeometry(Model model, Transform t = {}) : model_(model), pose_(t), frame_(t.rotation) {}
    CollisionGeometry(const Asset<Model>& asset, Transform t, CollisionIndex& index)
        : CollisionGeometry(asset ? *asset : Model{}, t) {
        if (asset) {
            index.prepare(asset);
            index_ = &index;
        }
    }
    bool valid(bool convex = false) const {
        if (model_.vertices.size() < 3 || !query::finite(pose_.position) || !query::finite(pose_.rotation) ||
            !query::finite(pose_.scale))
            return false;
        const auto scale = pose_.scale;
        const bool unitScale = scale.x == 1 && scale.y == 1 && scale.z == 1;
        if (index_ && !convex)
            return index_->kind_ != CollisionIndex::Kind::Empty &&
                   (unitScale || (query::finite(narrow::product(index_->box_.min, scale)) &&
                                  query::finite(narrow::product(index_->box_.max, scale))));
        for (const auto& v : model_.vertices) {
            const Vec3 p{v.x, v.y, v.z};
            if (!query::finite(unitScale ? p : narrow::product(p, scale))) return false;
        }
        if (convex) return true;
        if (model_.indices.size() < 3 || model_.indices.size() % 3) return false;
        for (auto i : model_.indices)
            if (i >= model_.vertices.size()) return false;
        return true;
    }

    // Conservative world bounds of the same relative translation as cast().
    // Inline, mutable geometry has no persistent bounds and uses the full list.
    bool sweptBounds(Vec3 delta, SpatialBounds& area) const {
        if (!index_) return false;
        using namespace query;
        const auto a = narrow::product(index_->box_.min, pose_.scale);
        const auto b = narrow::product(index_->box_.max, pose_.scale);
        const auto center = add(pose_.position, frame_.world(mul(add(a, b), .5f)));
        auto abs3 = [](Vec3 v) { return Vec3{std::abs(v.x), std::abs(v.y), std::abs(v.z)}; };
        const auto r = abs3(mul(sub(b, a), .5f));
        auto extent = add(add(mul(abs3(frame_.right), r.x), mul(abs3(frame_.up), r.y)), mul(abs3(frame_.back), r.z));
        const auto pad = mul(add(add(abs3(center), abs3(delta)), extent), 16 * FLT_EPSILON);
        extent = add(extent, add(pad, {.0001f, .0001f, .0001f}));
        area = SpatialBounds::around(center, extent);
        area.include(SpatialBounds::around(add(center, delta), extent));
        return area.valid();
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
        const bool sphere = !body.half.x && !body.half.y && !body.half.z;
        const auto core = sphere ? Core{} : Core::make(body, frame_);
        const auto from = frame_.local(sub(body.center, pose_.position)), motion = frame_.local(delta);
        const auto mid = add(from, mul(motion, .5f));
        const float radius = body.radius + body.half.x + body.half.y + body.half.z + 1.e-5f;
        const SweepAxis x(mid.x, motion.x, radius, pose_.scale.x);
        const SweepAxis y(mid.y, motion.y, radius, pose_.scale.y);
        const SweepAxis z(mid.z, motion.z, radius, pose_.scale.z);
        SweepContact best;
        const auto& indices = model_.indices;
        auto triangle = [&](unsigned i) {
            const auto& va = model_.vertices[indices[i]];
            const auto& vb = model_.vertices[indices[i + 1]];
            const auto& vc = model_.vertices[indices[i + 2]];
            if (x.outside(va.x, vb.x, vc.x) || z.outside(va.z, vb.z, vc.z) || y.outside(va.y, vb.y, vc.y)) return;
            const auto a = vertex(indices[i]), b = vertex(indices[i + 1]), c = vertex(indices[i + 2]);
            const auto n = unit(cross(sub(b, a), sub(c, a)));
            if (dot(n, n) < .9f || (!surface.twoSided && dot(n, sub(from, a)) < 0)) return;
            auto support = [&](Vec3 d) {
                auto point = dot(a, d) > dot(b, d) ? a : b;
                if (dot(c, d) > dot(point, d)) point = c;
                return add(point, core.support(d));
            };
            auto hit = sphere ? sweepSphere(from, motion, body.radius, a, b, c, n)
                              : advance(from, motion, body.radius, support, n);
            hit.triangle = i / 3;
            // A BVH may visit adjacent triangles in either order. Preserve
            // the original tie-breaker at seams, including the normal.
            if (hit && hit.fraction == best.fraction && hit.penetration == best.penetration && hit.triangle < best.triangle)
                best = hit;
            else best.include(hit);
        };
        if (index_) {
            index_->query(model_, x, y, z, [&](unsigned begin, unsigned end) {
                if (sphere && index_->heightField() &&
                    flatCell(model_, begin, pose_.scale, from, motion, body.radius, surface.twoSided, best)) return;
                for (unsigned i = begin; i < end; i += 3) triangle(i);
            });
        } else {
            for (unsigned i = 0; i + 2 < indices.size(); i += 3) {
                if (std::max({indices[i], indices[i + 1], indices[i + 2]}) >= model_.vertices.size()) return {};
                triangle(i);
            }
        }
        best.normal = frame_.world(best.normal);
        return best;
    }
};
} // namespace Alpha::Engine::Physics
