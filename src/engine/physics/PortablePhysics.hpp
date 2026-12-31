#pragma once

#include <Alpha/Engine/PortableContact.hpp>

namespace Alpha::Engine::Physics {
template <unsigned D, PhysicsScalar S = PortableScalar> struct PortableSolver {
    using Body = PortableBody<D, S>;
    S gravity[D]{};
    unsigned iterations{2};

    unsigned sweepAxis{};

    void orderByStart(auto bodies, unsigned* order, unsigned count) const {
        if (count < 2) return;
        auto start = [&](unsigned id) { return bodies[id].position[sweepAxis] - bodies[id].extent(sweepAxis); };
        S previous = start(order[0]);
        for (unsigned i = 1; i < count; ++i) {
            unsigned id = order[i], j = i;
            S left = start(id);
            if (!(previous > left)) {
                previous = left;
                continue;
            }
            do {
                order[j] = order[j - 1];
                --j;
            } while (j && start(order[j - 1]) > left);
            order[j] = id;
        }
    }

    template <class Notify> void advance(auto bodies, unsigned* order, unsigned count, S dt, Notify&& notify) {
        if (!(dt > S{}) || !count)
            return;
        S lo[D], hi[D];
        for (unsigned k = 0; k < D; ++k)
            lo[k] = hi[k] = bodies[order[0]].position[k];
        for (unsigned i = 0; i < count; ++i) {
            auto& b = bodies[order[i]];
            if (b.inverseMass > S{}) {
                S damping = b.damping > S{} ? S(1) / (S(1) + dt * b.damping) : S(1);
                for (unsigned k = 0; k < D; ++k) {
                    b.velocity[k] = (b.velocity[k] + gravity[k] * b.gravityScale * dt) * damping;
                    b.position[k] = b.position[k] + b.velocity[k] * dt;
                }
            }
            for (unsigned k = 0; k < D; ++k) {
                lo[k] = contact::minOf(lo[k], b.position[k]);
                hi[k] = contact::maxOf(hi[k], b.position[k]);
            }
        }
        if (sweepAxis >= D)
            sweepAxis = 0;
        S widest = (hi[sweepAxis] - lo[sweepAxis]) * S(1.125f);
        for (unsigned k = 0; k < D; ++k)
            if (hi[k] - lo[k] > widest) {
                widest = hi[k] - lo[k];
                sweepAxis = k;
            }
        for (unsigned pass = 0; pass < iterations; ++pass) {
            orderByStart(bodies, order, count);
            bool changed = false;
            unsigned candidate = 0;
            auto passive = [](const Body& body) { return !body.sensor && !(body.inverseMass > S{}); };
            for (unsigned i = 0; i < count; ++i) {
                auto& a = bodies[order[i]];
                unsigned first = i + 1;
                if (passive(a)) {
                    if (candidate <= i) {
                        candidate = first;
                        while (candidate < count && passive(bodies[order[candidate]])) ++candidate;
                    }
                    if (candidate == count) break;
                    first = candidate;
                }
                auto right = a.position[sweepAxis] + a.extent(sweepAxis);
                if (first > i + 1) {
                    const auto& skipped = bodies[order[first - 1]];
                    if (skipped.position[sweepAxis] - skipped.extent(sweepAxis) > right) continue;
                }
                for (unsigned j = first; j < count; ++j) {
                    auto& b = bodies[order[j]];
                    if (b.position[sweepAxis] - b.extent(sweepAxis) > right)
                        break;
                    if (!(a.mask & b.layer) || !(b.mask & a.layer))
                        continue;
                    const bool sensor = a.sensor || b.sensor;
                    if (!sensor && !(a.inverseMass > S{}) && !(b.inverseMass > S{}))
                        continue;
                    PortableContact<D, S> hit;
                    if (!contact::detect(a, b, hit))
                        continue;
                    changed = true;
                    if (!pass) {
                        notify(static_cast<const Body&>(a), static_cast<const Body&>(b), hit);
                        candidate = 0;
                    }
                    if (!sensor)
                        contact::resolve(a, b, hit);
                    right = a.position[sweepAxis] + a.extent(sweepAxis);
                }
            }
            if (!changed) break;
        }
    }
};

template <unsigned D, unsigned Capacity, PhysicsScalar S = PortableScalar> class PortableWorld {
    static_assert(Capacity > 0);
    using Body = PortableBody<D, S>;
    Body bodies_[Capacity]{};
    unsigned order_[Capacity]{};
    unsigned count_{}, used_{};
    bool stepping_{};
    unsigned sweepAxis_{};

  public:
    S gravity[D]{};
    unsigned iterations{2};
    static constexpr unsigned capacity = Capacity;
    unsigned size() const { return count_; }
    Body* add() {
        if (count_ == Capacity || stepping_)
            return nullptr;
        if (count_ == used_) {
            order_[count_] = used_++;
        } else {
            bodies_[order_[count_]] = {};
        }
        return &bodies_[order_[count_++]];
    }
    bool remove(const Body* item) {
        if (!stepping_)
            for (unsigned i = 0; i < count_; ++i)
                if (&bodies_[order_[i]] == item) {
                    auto id = order_[i];
                    order_[i] = order_[--count_];
                    order_[count_] = id;
                    return true;
                }
        return false;
    }
    void reset() {
        if (!stepping_)
            count_ = 0;
    }
    // Queries may run inside a contact callback. A body can have been moved
    // since the last step, so the sweep order cannot exclude any candidates.
    unsigned overlap(const Body& probe, auto&& notify) {
        struct QueryScope {
            bool& active;
            bool previous;
            ~QueryScope() { active = previous; }
        } scope{stepping_, stepping_};
        stepping_ = true;
        unsigned hits{};
        for (unsigned i = 0; i < count_; ++i) {
            const Body& body = bodies_[order_[i]];
            if (&body == &probe || !(body.layer & probe.mask) || !(body.mask & probe.layer)) continue;
            PortableContact<D, S> hit;
            if (!contact::detect(probe, body, hit)) continue;
            ++hits;
            notify(body, hit);
        }
        return hits;
    }
    void step(S dt, auto&& notify) {
        if (stepping_ || !(dt > S{}))
            return;
        stepping_ = true;
        struct Scope {
            bool& active;
            ~Scope() { active = false; }
        } scope{stepping_};
        PortableSolver<D, S> solver;
        for (unsigned i = 0; i < D; ++i)
            solver.gravity[i] = gravity[i];
        solver.iterations = iterations;
        solver.sweepAxis = sweepAxis_;
        solver.advance(bodies_, order_, count_, dt, notify);
        sweepAxis_ = solver.sweepAxis;
    }
    void step(S dt) {
        step(dt, [](const Body&, const Body&, const PortableContact<D, S>&) {});
    }
};
}
