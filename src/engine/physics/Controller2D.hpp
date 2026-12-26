#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>
#include <concepts>
#include <span>
#if ALPHA_PORTABLE_2D
#include <Alpha/Engine/PortableScene.hpp>
#else
#include <Alpha/Engine/Physics2D.hpp>
#endif
#include <cmath>

namespace Alpha::Engine::Physics {
template <class T>
concept Obstacle2D = requires(const T& data) {
    { data.x } -> std::convertible_to<float>;
    { data.y } -> std::convertible_to<float>;
    { data.width } -> std::convertible_to<float>;
    { data.height } -> std::convertible_to<float>;
    { data.capsule } -> std::convertible_to<bool>;
};

template <class T>
concept Movement2D = requires(const T& data) {
    { data.speed } -> std::convertible_to<float>;
    { data.acceleration } -> std::convertible_to<float>;
    { data.deceleration } -> std::convertible_to<float>;
};

struct Barrier2D {
    Point2D centre, half;
    float radius{};

    static Barrier2D from(Point2D p, const Obstacle2D auto& shape) {
        Point2D h{std::abs(float(shape.width)) / 2, std::abs(float(shape.height)) / 2};
        float r = shape.capsule ? std::min(h.x, h.y) : 0;
        return {p + Point2D{float(shape.x), float(shape.y)}, h - Point2D{r, r}, r};
    }
    Point2D difference(Point2D p) const {
        Point2D v = p - centre;
        return v - Point2D{std::clamp(v.x, -half.x, half.x), std::clamp(v.y, -half.y, half.y)};
    }
    float distance(Point2D p) const { return difference(p).length() - radius; }
};

class ObstacleBody2D {
#if ALPHA_PORTABLE_2D
    using World = PortableLayer<2, RigidBody2D>;
    unsigned id_ = World::invalid;
#else
    using World = World2D;
    b2BodyId id_{};
    Point2D size_{};
    bool capsule_{};
#endif

public:
    void release([[maybe_unused]] World& world) {
#if ALPHA_PORTABLE_2D
        if (id_ != World::invalid) world.release(id_);
        id_ = World::invalid;
#else
        if (b2Body_IsValid(id_)) b2DestroyBody(id_);
        id_ = b2_nullBodyId;
#endif
    }

    bool set(World& world, Point2D centre, Point2D size, bool capsule) {
        size = {std::abs(size.x), std::abs(size.y)};
#if ALPHA_PORTABLE_2D
        if (id_ == World::invalid) {
            id_ = world.insert({});
            if (id_ == World::invalid) return false;
        }
        auto& body = world.at(id_);
        auto radius = capsule ? std::min(size.x, size.y) * .5f : 0.f;
        body.inverseMass = SceneScalar{};
        body.radius = SceneScalar(radius);
        body.position[0] = SceneScalar(centre.x);
        body.position[1] = SceneScalar(centre.y);
        body.half[0] = SceneScalar(size.x * .5f - radius);
        body.half[1] = SceneScalar(size.y * .5f - radius);
#else
        if (b2Body_IsValid(id_) && size_ == size && capsule_ == capsule) {
            b2Body_SetTransform(id_, {centre.x, centre.y}, b2Rot_identity);
            return true;
        }
        auto next = world.create({centre.x, centre.y});
        if (!b2Body_IsValid(next)) return false;
        auto shape = capsule ? World::capsule(next, {size.x, size.y}, World::surface())
                             : World::rectangle(next, {size.x, size.y}, World::surface());
        if (!b2Shape_IsValid(shape)) {
            b2DestroyBody(next);
            return false;
        }
        release(world);
        id_ = next;
        size_ = size;
        capsule_ = capsule;
#endif
        return true;
    }
};

struct Controller2D {
    Point2D origin{};
    float bodyRadius{.22f};
    Point2D velocity{};

#if ALPHA_PORTABLE_2D
    using World = PortableLayer<2, RigidBody2D>;
    using Body = PortableBody<2, SceneScalar>;
    using S = SceneScalar;
    World* owner{};
    unsigned player{World::invalid};

    Point2D convert(Point2D p) const { return {origin.x + p.x, origin.y - p.y}; }

    void shape(Body& body, Point2D box) const {
        const bool rectangular = box.x > 0 && box.y > 0;
        body.half[0] = rectangular ? S(box.x * .5f) : S{};
        body.half[1] = rectangular ? S(box.y * .5f) : S{};
        body.radius = rectangular ? S{} : S(bodyRadius);
    }

    bool spawn(World& world, Point2D p, Point2D box = {}) {
        Body body;
        body.gravityScale = body.friction = S{};
        shape(body, box);
        owner = &world;
        player = world.insert(body);
        if (player == World::invalid)
            return false;
        teleport(p);
        return true;
    }

    bool boundary(World& world, Point2D anchor, std::span<const Point2D> edge, bool closed = true) const {
        if (edge.size() < 2)
            return true;
        Point2D a = convert(anchor + (closed ? edge.back() : edge.front()));
        for (auto point : edge) {
            Point2D b = convert(anchor + point);
            Body line;
            if (line.edge(S(a.x), S(a.y), S(b.x), S(b.y)) && world.insert(line) == World::invalid)
                return false;
            a = b;
        }
        return true;
    }


    void teleport(Point2D p) {
        auto q = convert(p);
        auto& body = owner->at(player);
        body.position[0] = S(q.x);
        body.position[1] = S(q.y);
    }
    Point2D position() const {
        auto& b = owner->at(player);
        return {float(b.position[0]) - origin.x, origin.y - float(b.position[1])};
    }
    Point2D speed() const {
        auto& b = owner->at(player);
        return {float(b.velocity[0]), -float(b.velocity[1])};
    }
    void apply() {
        auto& b = owner->at(player);
        b.velocity[0] = S(velocity.x);
        b.velocity[1] = S(-velocity.y);
    }
#else
    using World = Alpha::Engine::Physics::World2D;
    b2BodyId player{};

    b2Vec2 convert(Point2D p) const { return {origin.x + p.x, origin.y - p.y}; }

    bool spawn(World& world, Point2D p, Point2D box = {}) {
        player = world.create(convert(p), b2_dynamicBody, 0, 0, true);
        if (!b2Body_IsValid(player)) return false;
        auto shape = box.x > 0 && box.y > 0
            ? World::rectangle(player, {box.x, box.y}, World::surface(0))
            : World::disc(player, bodyRadius, World::surface(0));
        if (b2Shape_IsValid(shape)) return true;
        b2DestroyBody(player);
        player = b2_nullBodyId;
        return false;
    }

    bool boundary(World& world, Point2D anchor, std::span<const Point2D> edge, bool closed = true) const {
        if (edge.size() < 2)
            return true;
        auto body = world.create(convert(anchor));
        if (!b2Body_IsValid(body)) return false;
        Point2D a = closed ? edge.back() : edge.front();
        for (auto b : edge) {
            b2Vec2 from{a.x, -a.y}, to{b.x, -b.y};
            if (b2Distance(from, to) >= .005f && !b2Shape_IsValid(World::edge(body, from, to, World::surface(0)))) {
                b2DestroyBody(body);
                return false;
            }
            a = b;
        }
        return true;
    }


    void teleport(Point2D p) { b2Body_SetTransform(player, convert(p), b2Rot_identity); }

    Point2D position() const {
        auto p = b2Body_GetPosition(player);
        return {p.x - origin.x, origin.y - p.y};
    }

    Point2D speed() const {
        auto v = b2Body_GetLinearVelocity(player);
        return {v.x, -v.y};
    }
    void apply() { b2Body_SetLinearVelocity(player, {velocity.x, -velocity.y}); }
#endif

    bool obstacle(World& world, Point2D anchor, const Obstacle2D auto& shape) const {
        auto p = convert(anchor + Point2D{float(shape.x), float(shape.y)});
        return ObstacleBody2D{}.set(world, {p.x, p.y}, {float(shape.width), float(shape.height)}, shape.capsule);
    }

    bool reshape(World& world, Point2D anchor, Point2D box, float radius) {
#if ALPHA_PORTABLE_2D
        if (owner != &world || player == World::invalid) return false;
        bodyRadius = radius;
        shape(owner->at(player), box);
        teleport(anchor);
#else
        Controller2D next;
        next.origin = origin;
        next.bodyRadius = radius;
        if (!next.spawn(world, anchor, box)) return false;
        next.velocity = speed();
        next.apply();
        if (!b2Body_IsEnabled(player)) next.setEnabled(false);
        release();
        *this = next;
#endif
        return true;
    }

    void stop() {
        velocity = {};
        apply();
    }

    void release() {
#if ALPHA_PORTABLE_2D
        if (owner) owner->release(player);
        owner = nullptr;
        player = World::invalid;
#else
        if (b2Body_IsValid(player)) b2DestroyBody(player);
        player = b2_nullBodyId;
#endif
    }

    void setEnabled(bool enabled) {
        if (!enabled) stop();
#if ALPHA_PORTABLE_2D
        owner->at(player).mask = enabled ? ~0u : 0u;
#else
        if (enabled) b2Body_Enable(player);
        else b2Body_Disable(player);
#endif
    }

    void steer(Point2D input, const Movement2D auto& config, float step) {
        velocity = speed();
        Point2D target = input.limit(1) * std::max(0.f, float(config.speed));
        float rate = input.dot(input) ? config.acceleration : config.deceleration;
        velocity = velocity + (target - velocity).limit(std::max(0.f, rate) * step);
        apply();
    }
};
}
