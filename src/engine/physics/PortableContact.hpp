#pragma once

#include <Alpha/Engine/PhysicsScalar.hpp>
#include <type_traits>

namespace Alpha::Engine::Physics {
template <unsigned D, PhysicsScalar S = PortableScalar> struct PortableBody {
    static_assert(D == 2 || D == 3);
    S position[D]{}, velocity[D]{}, half[D]{};
    S radius{}, inverseMass{S(1)}, gravityScale{S(1)}, damping{}, friction{S(.3f)}, restitution{};
    unsigned layer{1}, mask{~0u}, user{};
    bool sensor{}, segment{}, descending{};

    bool edge(S x, S y, S u, S v) requires(D == 2) {
        const S dx = (u - x) / S(2), dy = (v - y) / S(2);
        if (dx == S{} && dy == S{})
            return false;
        *this = {};
        segment = true;
        descending = (dx < S{}) != (dy < S{});
        inverseMass = S{};
        position[0] = x + dx;
        position[1] = y + dy;
        half[0] = dx < S{} ? -dx : dx;
        half[1] = dy < S{} ? -dy : dy;
        return true;
    }

    S extent(unsigned axis) const { return half[axis] + radius; }
};

template <unsigned D, PhysicsScalar S = PortableScalar> struct PortableContact {
    S normal[D]{}, depth{};
};

namespace contact {
template <class S> constexpr S minOf(S a, S b) {
    return a < b ? a : b;
}

template <class S> constexpr S maxOf(S a, S b) {
    return a > b ? a : b;
}

template <class S> constexpr S magnitude(S a) {
    return a < S{} ? -a : a;
}

template <unsigned D, class S> S normalize(S (&v)[D]) {
    if constexpr (D == 2 && std::is_same_v<S, PortableFixed>) {
        if (v[0] == S{} || v[1] == S{}) {
            auto& x = v[0] == S{} ? v[1] : v[0];
            const S length = magnitude(x);
            if (length > S{}) x = x < S{} ? S(-1) : S(1);
            return length;
        }
    }
    S largest{};
    for (auto x : v)
        largest = maxOf(largest, magnitude(x));
    if (!(largest > S{}))
        return {};
    S dot{};
    for (auto& x : v) {
        x = x / largest;
        dot = dot + x * x;
    }
    S scale = squareRoot(dot);
    for (auto& x : v)
        x = x / scale;
    return scale * largest;
}

template <class S>
bool edgeContact(const PortableBody<2, S>& line, const PortableBody<2, S>& body, PortableContact<2, S>& hit) {
    const S x = body.position[0] - line.position[0], y = body.position[1] - line.position[1];
    const S u = line.half[0], v = line.descending ? -line.half[1] : line.half[1];
    const S w = body.half[0], h = body.half[1];
    const S dx = u + w + body.radius - magnitude(x), dy = line.half[1] + h + body.radius - magnitude(y);
    if (dx < S{} || dy < S{})
        return false;
    hit = dx < dy ? PortableContact<2, S>{{x < S{} ? S(-1) : S(1), S{}}, dx}
                  : PortableContact<2, S>{{S{}, y < S{} ? S(-1) : S(1)}, dy};
    auto axis = [&](S a, S b) {
        S n[]{a, b};
        if (normalize(n) == S{})
            return true;
        S projection = n[0] * x + n[1] * y;
        S span = magnitude(n[0] * u + n[1] * v) + w * magnitude(n[0]) + h * magnitude(n[1]);
        S depth = span + body.radius - magnitude(projection);
        if (depth < S{})
            return false;
        if (depth < hit.depth) {
            S sign = projection < S{} ? S(-1) : S(1);
            hit = {{n[0] * sign, n[1] * sign}, depth};
        }
        return true;
    };
    if (!axis(-v, u))
        return false;
    if (body.radius > S{}) {
        auto corner = [&](S a, S b) {
            return axis(a - maxOf(-w, minOf(w, a)), b - maxOf(-h, minOf(h, b)));
        };
        return corner(x - u, y - v) && corner(x + u, y + v);
    }
    return true;
}

template <unsigned D, class S>
bool detect(const PortableBody<D, S>& a, const PortableBody<D, S>& b, PortableContact<D, S>& hit) {
    if constexpr (D == 2) {
        if (a.segment)
            return !b.segment && edgeContact(a, b, hit);
        if (b.segment) {
            if (!edgeContact(b, a, hit))
                return false;
            for (auto& n : hit.normal)
                n = -n;
            return true;
        }
    }
    const S radius = a.radius + b.radius;
    S nearest{};
    unsigned axis = 0;
    S gaps[D]{};
    for (unsigned i = 0; i < D; ++i) {
        S delta = b.position[i] - a.position[i];
        S gap = magnitude(delta) - (a.half[i] + b.half[i]);
        if (gap > radius)
            return false;
        if (!i || gap > nearest) {
            axis = i;
            nearest = gap;
        }
        if (gap > S{})
            gaps[i] = delta < S{} ? -gap : gap;
    }
    hit = {};
    if (!(nearest > S{})) {
        hit.normal[axis] = b.position[axis] < a.position[axis] ? S(-1) : S(1);
        hit.depth = radius - nearest;
        return true;
    }
    const S distance = normalize(gaps);
    if (distance > radius)
        return false;
    for (unsigned i = 0; i < D; ++i)
        hit.normal[i] = gaps[i];
    hit.depth = radius - distance;
    return true;
}

template <unsigned D, class S>
void resolve(PortableBody<D, S>& a, PortableBody<D, S>& b, const PortableContact<D, S>& hit) {
    S ma = maxOf(S{}, a.inverseMass), mb = maxOf(S{}, b.inverseMass);
    if (!(ma > S{}) && !(mb > S{}))
        return;
    S share = ma > S{} ? (mb > S{} ? S(1) / (S(1) + mb / ma) : S(1)) : S{};
    S speed{}, relative[D]{};
    for (unsigned i = 0; i < D; ++i) {
        const S correction = hit.normal[i] * hit.depth;
        const S part = correction * share;
        a.position[i] = a.position[i] - part;
        b.position[i] = b.position[i] + (correction - part);
        relative[i] = b.velocity[i] - a.velocity[i];
        speed = speed + relative[i] * hit.normal[i];
    }
    if (!(speed < S{}))
        return;
    const S bounce = minOf(S(1), maxOf(S{}, maxOf(a.restitution, b.restitution)));
    const S push = -speed * (S(1) + bounce);
    const S limit = minOf(a.friction, b.friction) * push;
    S friction{};
    if (limit > S{}) {
        for (unsigned i = 0; i < D; ++i)
            relative[i] = relative[i] - speed * hit.normal[i];
        friction = minOf(limit, normalize(relative));
    }
    for (unsigned i = 0; i < D; ++i) {
        const S impulse = push * hit.normal[i] - friction * relative[i];
        const S part = impulse * share;
        a.velocity[i] = a.velocity[i] - part;
        b.velocity[i] = b.velocity[i] + (impulse - part);
    }
}
}
}
