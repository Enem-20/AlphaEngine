#pragma once

#include <box2d/box2d.h>
#include <algorithm>
#include <cmath>

namespace Alpha::Engine::Physics {
class World2D {
    b2WorldId id_{};

  public:
    explicit World2D(float gravity = 9.81f) {
        b2WorldDef config = b2DefaultWorldDef();
        config.gravity = {0, gravity};
        id_ = b2CreateWorld(&config);
    }
    World2D(const World2D&) = delete;
    World2D& operator=(const World2D&) = delete;
    ~World2D() { if (b2World_IsValid(id_)) b2DestroyWorld(id_); }
    b2WorldId id() const { return id_; }
    b2BodyId create(b2Vec2 p, b2BodyType type = b2_staticBody, float radians = 0, float gravity = 1,
                    bool lock = false, float damping = 0) {
        if (!b2World_IsValid(id_)) return b2_nullBodyId;
        auto config = b2DefaultBodyDef();
        config.position = p;
        config.type = type;
        config.gravityScale = gravity;
        config.rotation = b2MakeRot(radians);
        config.fixedRotation = lock;
        config.linearDamping = std::max(0.f, damping);
        return b2CreateBody(id_, &config);
    }
    static b2ShapeDef surface(float friction = .3f, float bounce = 0, float density = 1) {
        auto s = b2DefaultShapeDef();
        s.material.friction = std::clamp(friction, 0.f, 10.f);
        s.material.restitution = std::clamp(bounce, 0.f, 1.f);
        s.density = std::clamp(density, .001f, 1e5f);
        return s;
    }
    static b2ShapeId rectangle(b2BodyId id, b2Vec2 size, const b2ShapeDef& s) {
        auto box = b2MakeBox(std::max(.01f, size.x * .5f), std::max(.01f, size.y * .5f));
        return b2CreatePolygonShape(id, &s, &box);
    }
    static b2ShapeId disc(b2BodyId id, float radius, const b2ShapeDef& s) {
        b2Circle circle{{0, 0}, std::max(.01f, radius)};
        return b2CreateCircleShape(id, &s, &circle);
    }
    static b2ShapeId capsule(b2BodyId id, b2Vec2 size, const b2ShapeDef& s) {
        float dx = (size.x - size.y) * .5f;
        float r = std::max(.01f, std::min(size.x, size.y) * .5f);
        if (std::abs(dx) < .005f)
            return disc(id, r, s);
        b2Vec2 axis{std::max(0.f, dx), std::max(0.f, -dx)};
        b2Capsule c{{-axis.x, -axis.y}, axis, r};
        return b2CreateCapsuleShape(id, &s, &c);
    }
    static b2ShapeId edge(b2BodyId id, b2Vec2 a, b2Vec2 b, const b2ShapeDef& s) {
        if (b2Distance(a, b) < .005f) return b2_nullShapeId;
        b2Segment line{a, b};
        return b2CreateSegmentShape(id, &s, &line);
    }
    void step(float dt) { b2World_Step(id_, dt, 4); }
};
}
