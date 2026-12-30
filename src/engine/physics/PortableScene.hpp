#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>

#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <Alpha/Engine/PortablePhysics.hpp>
#include <Alpha/Engine/RigidBody.hpp>

namespace Alpha::Engine::Physics {
#if ALPHA_PHYSICS_FIXED
using SceneScalar = Fixed16;
#else
using SceneScalar = float;
#endif

template <unsigned D, class Component, PhysicsScalar S = SceneScalar> class PortableLayer {
    static constexpr unsigned limit = GameLimits::dynamic ? 0 : GameLimits::objects;
    using Body = PortableBody<D, S>;
    detail::GameBuffer<Body, limit> bodies_;
    detail::GameBuffer<unsigned, limit> order_;
    unsigned count_{}, used_{};
    struct Mass {
        S volume{}, inverse{};
        float density{};
    };
    detail::GameBuffer<Mass, limit> masses_;
    float unit_{1};
    bool sleeping_{};

    // Sleep only a contact-free layer with zero velocity and no effective
    // gravity. Transform edits or new neighbours must wake the entire layer
    // before this step's solver, including previously stationary bodies.
    static bool quiet(const Body& b, const PortableSolver<D, S>& solver) {
        if (b.sensor) return false;
        if (b.inverseMass == S{}) return true;
        for (unsigned k = 0; k < D; ++k)
            if (b.velocity[k] != S{} || (b.gravityScale != S{} && solver.gravity[k] != S{})) return false;
        return true;
    }

    bool read(Body& body, Mass& mass, const auto& transform, const Component& rb) const {
        bool changed = rb.fixed != (body.inverseMass == S{});
        if (mass.density != rb.density || mass.inverse == S{}) {
            mass.density = rb.density;
            mass.inverse = S(1) / contact::maxOf(S(.001f), S(rb.density) * mass.volume);
        }
        body.inverseMass = rb.fixed ? S{} : mass.inverse;
        auto receive = [&](unsigned axis, float value) {
            if (value != float(body.position[axis]) * unit_) {
                body.position[axis] = S(value / unit_);
                changed = true;
            }
        };
        receive(0, transform.position.x);
        receive(1, transform.position.y);
        auto velocity = [&](unsigned axis, float value) {
            if (rb.fixed) body.velocity[axis] = S{};
            else if (value != float(body.velocity[axis])) {
                body.velocity[axis] = S(value);
                changed = true;
            }
        };
        velocity(0, rb.vx);
        velocity(1, rb.vy);
        if constexpr (D == 3) {
            receive(2, transform.position.z);
            velocity(2, rb.vz);
            body.gravityScale = rb.gravity ? S(1) : S{};
        } else {
            body.gravityScale = S(rb.gravity);
        }
        body.damping = S(rb.damping);
        body.restitution = S(rb.restitution);
        body.friction = S(rb.friction);
        return changed;
    }

  public:
    using Time = S;
    PortableSolver<D, S> solver;

    PortableLayer() { solver.gravity[1] = S(D == 2 ? 9.81f : -9.81f); }
    void reset() { count_ = used_ = 0; sleeping_ = false; }
    bool sleeping() const { return sleeping_; }
    void inheritSettings(const PortableLayer& other) {
        solver = other.solver;
        unit_ = other.unit_;
    }
    bool reserve(unsigned count) {
        return bodies_.ensure(count) && order_.ensure(count) && masses_.ensure(count);
    }
    void pixelsPerUnit(float scale) {
        if (D == 2 && count_ == 0 && scale >= .001f)
            unit_ = scale;
    }
    static constexpr unsigned invalid = ~0u;
    unsigned insert(Body body) {
        if (!reserve(count_ + 1))
            return invalid;
        if (count_ == used_)
            order_[count_] = used_++;
        unsigned id = order_[count_++];
        sleeping_ = false;
        body.user = invalid;
        bodies_[id] = body;
        return id;
    }
    Body& at(unsigned id) { sleeping_ = false; return bodies_[id]; }
    bool release(unsigned id) {
        for (unsigned i = 0; i < count_; ++i) {
            if (order_[i] != id) continue;
            order_[i] = order_[--count_];
            order_[count_] = id;
            return true;
        }
        return false;
    }
    void step(float dt) {
        sleeping_ = false;
        solver.advance(bodies_.data(), order_.data(), count_, S(dt), [](const auto&, const auto&, const auto&) {});
    }
    bool contains(unsigned index) const {
        for (unsigned i = 0; i < count_; ++i)
            if (bodies_[order_[i]].user == index) return true;
        return false;
    }

    void retain(auto&& keep) {
        for (unsigned i = 0; i < count_;) {
            const auto id = order_[i];
            const auto index = bodies_[id].user;
            if (index == invalid || keep(index)) ++i;
            else {
                order_[i] = order_[--count_];
                order_[count_] = id;
            }
        }
    }

    bool add(unsigned index, const auto& transform, const Component& rb, float width, float height) {
        if (index == invalid)
            return false;
        auto id = insert({});
        if (id == invalid)
            return false;
        auto half = [](float size) { return contact::maxOf(S(.005f), contact::magnitude(S(size)) * S(.5f)); };
        Body& body = bodies_[id];
        body.user = index;
        S volume;
        if constexpr (D == 2) {
            S x = half(width / unit_), y = half(height / unit_);
            body.radius = (rb.circle || rb.capsule) ? contact::minOf(x, y) : S{};
            body.half[0] = rb.circle ? S{} : x - body.radius;
            body.half[1] = rb.circle ? S{} : y - body.radius;
            volume = (body.radius > S{})
                         ? body.radius * (S(3.14159265f) * body.radius + S(4) * (body.half[0] + body.half[1]))
                         : S(4) * x * y;
        } else {
            S x = half(transform.scale.x), y = half(transform.scale.y), z = half(transform.scale.z);
            if (rb.sphere || rb.capsule) {
                body.radius = contact::minOf(x, contact::minOf(y, z));
                if (!rb.sphere) body.half[1] = y - body.radius;
                volume = (S(4.1887902f) * body.radius + S(6.2831853f) * body.half[1]) * body.radius * body.radius;
            } else {
                body.half[0] = x;
                body.half[1] = y;
                body.half[2] = z;
                volume = S(8) * x * y * z;
            }
        }
        auto& mass = masses_[id];
        mass = {volume};
        read(body, mass, transform, rb);
        return true;
    }

    void tick(S dt, auto&& find) {
        unsigned active = 0;
        bool writeBack = false;
        bool stationary = dt > S{} && solver.iterations;
        bool moved{};
        for (unsigned i = 0; i < count_;) {
            auto& body = bodies_[order_[i]];
            if (body.user == invalid) {
                stationary = false;
                if (i != active) {
                    auto id = order_[i];
                    order_[i] = order_[active];
                    order_[active] = id;
                }
                ++active;
                ++i;
                continue;
            }
            auto* obj = find(body.user);
            auto* rb = obj ? obj->template getComponent<Component>() : nullptr;
            if (!rb) {
                auto free = order_[i];
                order_[i] = order_[--count_];
                order_[count_] = free;
                continue;
            }
            if constexpr (requires { obj->active(); }) {
                if (!obj->active()) {
                    stationary = false;
                    ++i;
                    continue;
                }
            }
            auto id = order_[i];
            moved |= read(body, masses_[id], obj->transform(), *rb);
            stationary = stationary && quiet(body, solver);
            writeBack |= body.inverseMass != S{};
            order_[i] = order_[active];
            order_[active++] = id;
            ++i;
        }
        if (stationary && !writeBack) {
            sleeping_ = true;
            return;
        }
        if (sleeping_ && stationary && !moved) return;
        sleeping_ = stationary;
        solver.advance(bodies_.data(), order_.data(), active, dt,
                       [&](const auto&, const auto&, const auto&) { sleeping_ = false; });
        if (!writeBack) return;
        for (unsigned i = 0; i < active; ++i) {
            auto& body = bodies_[order_[i]];
            if (body.user == invalid || body.inverseMass == S{})
                continue;
            auto* obj = find(body.user);
            auto* rb = obj->template getComponent<Component>();
            auto& p = obj->transform().position;
            p.x = float(body.position[0]) * unit_;
            p.y = float(body.position[1]) * unit_;
            rb->vx = float(body.velocity[0]);
            rb->vy = float(body.velocity[1]);
            if constexpr (D == 3) {
                p.z = float(body.position[2]);
                rb->vz = float(body.velocity[2]);
            }
        }
    }
};
}
