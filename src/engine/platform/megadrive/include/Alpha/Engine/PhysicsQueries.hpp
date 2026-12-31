#pragma once

#include <Alpha/Engine/Physics.hpp>
#include <Alpha/Engine/detail/PhysicsWide.hpp>

namespace Alpha::Engine::MegaDrive {
struct QueryFilter {
    unsigned mask{~0u}, ignore{};
    bool sensors{true};
};

template<unsigned D> class PhysicsQueries {
    using Body = Physics::PortableBody<D, Fixed>;
    using Wide = physics_detail::Wide;
    using Natural = physics_detail::Natural;
public:
    struct Point {
        Fixed axis[D]{};
        Fixed& operator[](unsigned i) { return axis[i]; }
        Fixed operator[](unsigned i) const { return axis[i]; }
    };
    struct Hit {
        const Body* body{};
        Point point{}, normal{};
        unsigned fraction{}; // 0 at start, 65536 at the far endpoint
        explicit operator bool() const { return body != nullptr; }
    };
private:
    // Each breakpoint is a ratio in [0,1] whose denominator is at most
    // 65534, so exact slab comparisons only require unsigned 32-bit products.
    struct Time {
        unsigned n{}, d{1};
        bool operator<(Time t) const { return n * t.d < t.n * d; }
        unsigned fraction() const { return ((n << 16) + d / 2) / d; }
    };
    static int abs(int x) { return x < 0 ? -x : x; }
    static void normalize(Point& n, const int (&v)[D]) {
        Natural sum = 0;
        for (auto x : v) sum += Wide(x) * x;
        const unsigned length = physics_detail::root(sum);
        if (!length) return;
        for (unsigned i = 0; i < D; ++i)
            n[i] = Fixed::fromRaw(physics_detail::nearest(Wide(v[i]) * Fixed::one, length));
    }
    struct Path {
        int origin[D], motion[D];
        // A rounded box is the zero set of distance-to-core <= radius.
        // Splitting at core faces leaves at most 2*D+1 quadratic intervals.
        bool rounded(const int (&p)[D], const int (&half)[D], unsigned radius, Hit& hit) const {
            Time split[2 * D + 2]{};
            unsigned count = 1;
            for (unsigned i = 0; i < D; ++i) {
                const int d = motion[i];
                if (!d) continue;
                for (int sign = -1; sign <= 1; sign += 2) {
                    const int delta = sign * half[i] - p[i];
                    if (!delta || (delta < 0) != (d < 0) || abs(delta) >= abs(d)) continue;
                    Time t{unsigned(abs(delta)), unsigned(abs(d))};
                    unsigned j = count++;
                    while (t < split[j - 1]) {
                        split[j] = split[j - 1];
                        --j;
                    }
                    split[j] = t;
                }
            }
            split[count++] = {1, 1};
            auto inside = [&](Time t) {
                const unsigned r = radius * t.d;
                Natural budget = Natural(r) * r;
                for (unsigned i = 0; i < D; ++i) {
                    Wide gap = Wide(p[i]) * t.d + Wide(motion[i]) * t.n;
                    gap = (gap < 0 ? -gap : gap) - Wide(half[i]) * t.d;
                    if (gap <= 0) continue;
                    if (gap > r || Natural(gap * gap) > budget) return false;
                    budget -= Natural(gap * gap);
                }
                return true;
            };
            for (unsigned j = 1; j < count; ++j) {
                const auto lo = split[j - 1], hi = split[j];
                if (!(lo < hi)) continue;
                if (inside(lo)) {
                    hit.fraction = lo.fraction();
                    return true;
                }
                // The mediant lies strictly inside this interval.
                const unsigned n = lo.n + hi.n, den = lo.d + hi.d;
                int offset[D]{}, v[D]{};
                Wide a = 0, b = 0;
                for (unsigned i = 0; i < D; ++i) {
                    const Wide x = Wide(p[i]) * den + Wide(motion[i]) * n;
                    if ((x < 0 ? -x : x) <= Wide(half[i]) * den) continue;
                    offset[i] = p[i] + (x < 0 ? half[i] : -half[i]);
                    v[i] = motion[i];
                    a += Wide(v[i]) * v[i];
                    b -= Wide(v[i]) * offset[i];
                }
                if (!a || b * lo.d <= a * lo.n || (b * hi.d > a * hi.n && !inside(hi))) continue;
                // b*b can exceed 64 bits, but |v|²*r² fits. Subtract the
                // squared cross products individually, rejecting misses early.
                Natural disc = Natural(a) * radius * radius;
                for (unsigned i = 0; i < D; ++i) {
                    for (unsigned k = 0; k < i; ++k) {
                        const Wide cross = Wide(v[i]) * offset[k] - Wide(v[k]) * offset[i];
                        const Natural m = cross < 0 ? -cross : cross;
                        if (m > 0xffffffffu || m * m > disc) return false;
                        disc -= m * m;
                    }
                }
                unsigned shift = 16;
                while (shift && disc < (1ull << 62)) {
                    disc <<= 2;
                    --shift;
                }
                const Wide root = Wide(physics_detail::root(disc)) << shift;
                hit.fraction = unsigned(physics_detail::nearest((b << 16) - root, a));
                return true;
            }
            return false;
        }
        bool test(const Body& body, Hit& hit) const {
            int p[D], half[D];
            int radius = body.radius.raw();
            if (radius < 0) return false;
            Time lo{}, hi{1, 1};
            unsigned face = 0, entering = 0;
            int depth = 0;
            for (unsigned i = 0; i < D; ++i) {
                p[i] = origin[i] - body.position[i].raw();
                half[i] = body.half[i].raw();
                if (half[i] < 0) return false;
                const int bound = half[i] + radius;
                if (!i || bound - abs(p[i]) < depth) {
                    depth = bound - abs(p[i]);
                    face = i;
                }
                const int start = motion[i] < 0 ? -p[i] : p[i];
                const int length = abs(motion[i]);
                if (start > bound || start + length < -bound) return false;
                if (start < -bound) {
                    Time t{unsigned(-bound - start), unsigned(length)};
                    if (lo < t) {
                        lo = t;
                        entering = i;
                    }
                }
                if (start + length > bound) {
                    Time t{unsigned(bound - start), unsigned(length)};
                    if (t < hi) hi = t;
                }
                if (hi < lo) return false;
            }
            hit.fraction = lo.fraction();
            if constexpr (D == 2) {
                if (body.segment) {
                    const int u = half[0], v = body.descending ? -half[1] : half[1];
                    const Wide den = Wide(motion[0]) * v - Wide(motion[1]) * u;
                    const Wide num = Wide(p[1]) * u - Wide(p[0]) * v;
                    const Wide side = Wide(p[1]) * motion[0] - Wide(p[0]) * motion[1];
                    if (!den) {
                        if (num) return false;
                    } else {
                        if (den > 0 ? (num < 0 || num > den || side < -den || side > den)
                                    : (num > 0 || num < den || side > -den || side < den)) return false;
                        hit.fraction = unsigned(physics_detail::nearest((den < 0 ? -num : num) << 16,
                                                                        den < 0 ? -den : den));
                    }
                    const int scale = den < 0 ? -64 : 64;
                    const int normal[]{-v * scale, u * scale};
                    normalize(hit.normal, normal);
                    return true;
                }
            }
            if (radius && !rounded(p, half, unsigned(radius), hit)) return false;
            if (radius) {
                int normal[D]{};
                bool outside = false;
                for (unsigned i = 0; i < D; ++i) {
                    const Wide x = Wide(p[i]) * 65536 + Wide(motion[i]) * hit.fraction;
                    const Wide gap = (x < 0 ? -x : x) - Wide(half[i]) * 65536;
                    if (gap <= 0) continue;
                    normal[i] = physics_detail::nearest(x < 0 ? -gap : gap, 1024);
                    outside |= normal[i] != 0;
                }
                if (outside) {
                    normalize(hit.normal, normal);
                    return true;
                }
            }
            if (lo.n) face = entering;
            hit.normal[face] = Fixed(p[face] < 0 ? -1 : 1);
            return true;
        }
    };
    static Hit cast(auto& source, Point start, Point end, QueryFilter filter, bool relative) {
        Path path;
        for (unsigned i = 0; i < D; ++i) {
            path.origin[i] = start[i].raw();
            path.motion[i] = end[i].raw() - (relative ? 0 : start[i].raw());
        }
        Hit best;
        auto test = [&](const Body& body) {
            if (!(body.layer & filter.mask) || !body.mask || (filter.ignore && body.user == filter.ignore)
                || (!filter.sensors && body.sensor)) return;
            Hit h;
            if (!path.test(body, h) || (best && best.fraction <= h.fraction)) return;
            h.body = &body;
            best = h;
        };
        if constexpr (requires { test(source); }) test(source);
        else if constexpr (requires { source.template each<Body>(test); }) source.template each<Body>(test);
        else if constexpr (requires { source.overlap(Body{}, test); }) {
            Body probe;
            probe.layer = ~0u;
            probe.mask = filter.mask;
            for (auto& h : probe.half) h = Fixed::fromRaw(32767);
            source.overlap(probe, [&](const Body& body, const auto&) { test(body); });
        } else for (const Body& b : source) test(b);
        if (best) {
            for (unsigned i = 0; i < D; ++i) {
                const int d = path.motion[i];
                const int delta = int((unsigned(abs(d)) * best.fraction + 32768) >> 16);
                best.point[i] = Fixed::fromRaw(path.origin[i] + (d < 0 ? -delta : delta));
            }
        }
        return best;
    }
public:
    // The source can be a single body, a C array, a PortableWorld, or a
    // cartridge runtime. Each query borrows live bodies and owns no storage.
    static Hit segment(auto& source, Point start, Point end, QueryFilter filter = {}) {
        return cast(source, start, end, filter, false);
    }
    static Hit raycast(auto& source, Point start, Point delta, QueryFilter filter = {}) {
        return cast(source, start, delta, filter, true);
    }
};

using Queries2D = PhysicsQueries<2>;
using Queries3D = PhysicsQueries<3>;
}
