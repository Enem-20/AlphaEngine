#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <cmath>
#include <span>

namespace Alpha::Engine {
// Non-owning path over game data or generated constant control points. The
// parameter runs from 0 to 1 with one equal interval per segment. Sampling
// touches at most four points, including on a closed path.
struct Spline3D {
    std::span<const Vec3> points;
    bool closed{};
    bool smooth{true};

    constexpr unsigned segments() const noexcept {
        if (points.size() < (closed ? 3u : 2u) || points.size() > (1u << 24)) return 0;
        return unsigned(points.size()) - unsigned(!closed);
    }
    // Check at the authoring or binding boundary, not on each sample.
    bool valid() const noexcept {
        if (!segments()) return false;
        for (unsigned i = 0; i < points.size(); ++i) {
            const Vec3 p = points[i];
            if (!(std::abs(p.x) <= 1.e8f && std::abs(p.y) <= 1.e8f && std::abs(p.z) <= 1.e8f)) return false;
            if (i || closed) {
                auto v = difference(p, points[i ? i-1 : points.size()-1]);
                if (!(square(v) > 1.e-10f)) return false;
            }
        }
        return true;
    }
    Vec3 position(float t) const noexcept { return sample<false>(t); }
    Vec3 tangent(float t) const noexcept { return sample<true>(t); }

private:
    static constexpr Vec3 difference(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
    static constexpr float square(Vec3 a) { return a.x*a.x + a.y*a.y + a.z*a.z; }
    static constexpr Vec3 scaled(Vec3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
    // Symmetric chord weighting gives a shared derivative at each knot.
    // Limiting the influence of long neighbours prevents a short segment
    // from reversing direction between collinear knots.
    Vec3 slope(unsigned i, Vec3 chord) const noexcept {
        const auto last = unsigned(points.size()) - 1;
        if (!closed && (i == 0 || i == last)) return chord;
        const auto a = points[i ? i-1 : last], b = points[i == last ? 0 : i+1];
        const float u = square(difference(points[i], a)), v = square(difference(b, points[i]));
        return u + v > 0 ? scaled(difference(b, a), (u < v ? u : v)/(u+v)) : Vec3{};
    }
    template<bool direction> Vec3 sample(float t) const noexcept {
        const auto n = segments();
        if (!n || !std::isfinite(t)) return {};
        const float f = t <= 0 ? 0 : t >= 1 ? float(n) : t*n;
        const unsigned i = f < n ? unsigned(f) : n-1;
        const unsigned j = i+1 == points.size() ? 0 : i+1;
        const auto a = points[i], b = points[j], v = difference(b, a);
        const float u = f-i;
        if constexpr (!direction) {
            if (!u) return a;
            if (u == 1) return b;
        }
        Vec3 delta = v;
        if (smooth && n > 1) {
            const Vec3 start = slope(i, v), end = slope(j, v);
            // Cubic Hermite basis, with its analytic derivative for headings.
            const float x = direction ? 6*u*(1-u) : u*u*(3-2*u);
            const float y = direction ? (1-u)*(1-3*u) : u*(1-u)*(1-u);
            const float z = direction ? u*(3*u-2) : u*u*(u-1);
            delta = {v.x*x + start.x*y + end.x*z,
                     v.y*x + start.y*y + end.y*z,
                     v.z*x + start.z*y + end.z*z};
        } else if constexpr (!direction) delta = scaled(v, u);
        if constexpr (direction) {
            if (square(delta) < 1.e-16f) delta = v;
            const float length = std::sqrt(square(delta));
            return length > 0 ? scaled(delta, 1/length) : Vec3{};
        } else return {a.x + delta.x, a.y + delta.y, a.z + delta.z};
    }
};
} // namespace Alpha::Engine
