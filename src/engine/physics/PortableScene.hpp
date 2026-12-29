#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>

#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <Alpha/Engine/PortablePhysics.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#if ALPHA_HAS_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif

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

    void read(Body& body, Mass& mass, const auto& transform, const Component& rb) const {
        if (mass.density != rb.density || mass.inverse == S{}) {
            mass.density = rb.density;
            mass.inverse = S(1) / contact::maxOf(S(.001f), S(rb.density) * mass.volume);
        }
        body.inverseMass = rb.fixed ? S{} : mass.inverse;
        auto receive = [&](unsigned axis, float value) {
            if (value != float(body.position[axis]) * unit_)
                body.position[axis] = S(value / unit_);
        };
        receive(0, transform.position.x);
        receive(1, transform.position.y);
        if (rb.fixed || rb.vx != float(body.velocity[0]))
            body.velocity[0] = rb.fixed ? S{} : S(rb.vx);
        if (rb.fixed || rb.vy != float(body.velocity[1]))
            body.velocity[1] = rb.fixed ? S{} : S(rb.vy);
        if constexpr (D == 3) {
            receive(2, transform.position.z);
            if (rb.fixed || rb.vz != float(body.velocity[2]))
                body.velocity[2] = rb.fixed ? S{} : S(rb.vz);
            body.gravityScale = rb.gravity ? S(1) : S{};
        } else {
            body.gravityScale = S(rb.gravity);
        }
        body.damping = S(rb.damping);
        body.restitution = S(rb.restitution);
        body.friction = S(rb.friction);
    }

  public:
    using Time = S;
    PortableSolver<D, S> solver;

    PortableLayer() { solver.gravity[1] = S(D == 2 ? 9.81f : -9.81f); }
    void reset() { count_ = used_ = 0; }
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
        body.user = invalid;
        bodies_[id] = body;
        return id;
    }
    Body& at(unsigned id) { return bodies_[id]; }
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
#if ALPHA_HAS_ADAPTIVE_UPDATE
        bool stationary = D == 3;
#endif
        for (unsigned i = 0; i < count_;) {
            auto& body = bodies_[order_[i]];
            if (body.user == invalid) {
#if ALPHA_HAS_ADAPTIVE_UPDATE
                stationary = false;
#endif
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
                    ++i;
                    continue;
                }
            }
            auto id = order_[i];
            bool refresh = true;
#if ALPHA_HAS_ADAPTIVE_UPDATE
            if constexpr (D == 3 && requires { obj->id(); }) {
                // Do not remove a distant body from the active partition: a
                // nearby dynamic body can hit it on this very step. Only the
                // fixed body's unchanged input sync can be deferred.
                if (rb->fixed && body.inverseMass == S{} && !body.sensor &&
                    AdaptiveUpdate::deferred<&AdaptiveUpdate::physics>(*obj)) {
                    const auto p = obj->transform().position;
                    refresh = float(body.position[0]) != p.x || float(body.position[1]) != p.y ||
                              float(body.position[2]) != p.z || masses_[id].density != rb->density ||
                              body.friction != S(rb->friction) || body.restitution != S(rb->restitution) ||
                              body.damping != S(rb->damping) || body.gravityScale != S(rb->gravity ? 1 : 0);
                }
                stationary &= !refresh;
            }
            else stationary = false;
#endif
            if (refresh) read(body, masses_[id], obj->transform(), *rb);
            writeBack |= body.inverseMass != S{};
            order_[i] = order_[active];
            order_[active++] = id;
            ++i;
        }
#if ALPHA_HAS_ADAPTIVE_UPDATE
        if (stationary) return;
#endif
        solver.advance(bodies_.data(), order_.data(), active, dt, [](const auto&, const auto&, const auto&) {});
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
