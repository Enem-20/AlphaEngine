#include "Check.hpp"
#include <Alpha/Engine/PortablePhysics.hpp>
#include <Alpha/Engine/PortableScene.hpp>
#include <cmath>

using namespace Alpha::Engine::Physics;

template <unsigned D, class S> void checkWorld() {
    PortableWorld<D, 3, S> world;
    S tick(1.f / 60);
    auto* floor = world.add();
    auto* ball = world.add();
    auto* box = world.add();
    CHECK(!world.add() && world.size() == 3);
    floor->inverseMass = S{};
    for (unsigned i = 0; i < D; ++i) {
        floor->half[i] = S(10);
        box->half[i] = S(.5f);
    }
    floor->half[1] = S(.5f);
    floor->position[1] = S(-.5f);
    world.gravity[1] = S(-9.81f);
    ball->radius = S(.5f);
    ball->position[0] = S(-2);
    ball->position[1] = S(3);
    box->position[1] = S(5);
    box->velocity[0] = S(1);
    for (int i = 0; i < 240; ++i)
        world.step(tick);
    CHECK(std::abs(float(box->position[1]) - .5f) < .001f);
    CHECK(std::abs(float(ball->position[1]) - .5f) < .001f);
    CHECK(box->position[0] > S{} && std::abs(float(box->velocity[0])) < .001f);
    CHECK(floor->position[1] == S(-.5f));
    CHECK(world.remove(ball) && !world.remove(ball));
    CHECK(world.add() == ball && ball->radius == S{});
    world.reset();
    CHECK(world.size() == 0);
    world.gravity[1] = S{};
    auto* a = world.add();
    auto* b = world.add();
    a->radius = b->radius = S(.5f);
    a->position[D - 1] = S(-.5f);
    b->position[D - 1] = S(.5f);
    a->restitution = S(1);
    a->velocity[D - 1] = S(2);
    b->velocity[D - 1] = S(-1);
    int count = 0;
    world.step(tick, [&](const auto&, const auto&, const auto& hit) {
        CHECK(hit.depth > S{});
        CHECK(!world.add() && !world.remove(a));
        ++count;
    });
    CHECK(count == 1 && a->velocity[D - 1] == S(-1) && b->velocity[D - 1] == S(2));
    world.reset();
    a = world.add();
    b = world.add();
    for (unsigned i = 0; i < D; ++i)
        a->half[i] = S(1);
    b->position[0] = b->position[1] = S(1.4f);
    b->radius = S(.5f);
    b->sensor = true;
    count = 0;
    auto hit = [&](const auto&, const auto&, const auto&) { ++count; };
    world.step(tick, hit);
    CHECK(count == 0);
    b->position[0] = S(1.1f);
    world.step(tick, hit);
    CHECK(count == 1 && b->position[0] == S(1.1f));
    b->mask = 0;
    world.step(tick, hit);
    CHECK(count == 1);
    b->mask = ~0u;
    b->sensor = false;
    a->inverseMass = S{};
    world.step(tick);
    CHECK(b->position[0] > S(1.1f) && b->position[1] > S(1.4f));
    world.reset();
    a = world.add();
    a->velocity[0] = S(5);
    a->damping = S(1);
    world.step(S{});
    CHECK(a->position[0] == S{});
    world.step(S(1));
    CHECK(a->position[0] == S(2.5f));
}

template <class Component> struct Object {
    struct Vector {
        float x{}, y{}, z{};
    };
    struct Transform {
        Vector position{}, scale{1, 1, 1};
    } t;
    Component body{};
    bool alive{true}, enabled{true};
    bool active() const { return enabled; }
    template <class T> T* getComponent() { return alive ? &body : nullptr; }
    auto& transform() { return t; }
};

template <class S> void checkLayers() {
    PortableLayer<2, RigidBody2D, S> layer;
    Object<RigidBody2D> a, b;
    layer.pixelsPerUnit(16);
    a.t.position.x = 38000;
    a.body.fixed = true;
    a.body.gravity = 0;
    a.body.circle = true;
    b.t.position.x = 4096;
    b.body.vx = .001f;
    b.body.gravity = 0;
    CHECK(layer.add(0, a.t, a.body, 12, 12) && layer.add(1, b.t, b.body, 4, 4));
    auto find = [&](unsigned i) { return i ? &b : &a; };
    S dt(1.f / 60);
    for (unsigned i = 0; i < 600; ++i)
        layer.tick(dt, find);
    CHECK(a.t.position.x == 38000 && b.t.position.x > 4096.1f);
    a.body.fixed = false;
    a.body.vx = 1;
    b.body.fixed = true;
    float x = b.t.position.x;
    layer.tick(dt, find);
    CHECK(a.t.position.x > 38000 && x == b.t.position.x);
    a.enabled = false;
    float paused = a.t.position.x;
    layer.tick(dt, find);
    CHECK(a.t.position.x == paused);
    a.enabled = true;
    layer.tick(dt, find);
    CHECK(a.t.position.x > paused);
    b.alive = false;
    layer.tick(dt, find);
    b.alive = true;
    CHECK(layer.add(1, b.t, b.body, 4, 4));
    a.t.position.x = 100;
    layer.tick(dt, find);
    CHECK(a.t.position.x > 100 && a.t.position.x < 101);
    PortableLayer<3, RigidBody3D, S> space;
    Object<RigidBody3D> floor, ball;
    floor.body.fixed = true;
    floor.t.position.y = -.5f;
    floor.t.scale.x = floor.t.scale.z = 12;
    ball.body.sphere = true;
    ball.t.position.y = 4;
    ball.body.vz = .2f;
    CHECK(space.add(0, floor.t, floor.body, 0, 0) && space.add(1, ball.t, ball.body, 0, 0));
    for (int i = 0; i < 180; ++i)
        space.tick(dt, [&](unsigned index) { return index ? &ball : &floor; });
    CHECK(std::abs(ball.t.position.y - .5f) < .001f && ball.t.position.z > .1f);
    space.reset();
    ball.body.sphere = false;
    ball.body.capsule = true;
    ball.t.scale.y = 2;
    ball.t.position.y = 4;
    CHECK(space.add(0, floor.t, floor.body, 0, 0) && space.add(1, ball.t, ball.body, 0, 0));
    CHECK(std::abs(float(space.at(1).radius) - .5f) < .001f &&
          std::abs(float(space.at(1).half[1]) - .5f) < .001f);
    for (int i = 0; i < 180; ++i)
        space.tick(dt, [&](unsigned index) { return index ? &ball : &floor; });
    CHECK(std::abs(ball.t.position.y - 1.f) < .001f);

    // A stationary body with gravity off may sleep. Both an external
    // velocity and moving a fixed support into it must wake it immediately.
    auto tick = [&] { space.tick(dt, [&](unsigned index) { return index ? &ball : &floor; }); };
    ball.t.position = {0, 3, 0};
    ball.body = {.gravity = false};
    tick();
    CHECK(space.sleeping());
    tick();
    CHECK(space.sleeping() && ball.t.position.y == 3);
    ball.body.vx = 1;
    tick();
    CHECK(!space.sleeping() && ball.t.position.x > 0);
    ball.body.vx = 0;
    tick();
    CHECK(space.sleeping());
    floor.t.position.y = 2;
    tick();
    CHECK(!space.sleeping() && ball.t.position.y > 3);
    floor.t.position.y = -.5f;
    tick();
    ball.body.gravity = true;
    tick();
    CHECK(!space.sleeping() && ball.body.vy < 0);
}

void checkStaticSensors() {
    PortableWorld<2, 9> world;
    for (unsigned i = 0; i < 9; ++i) {
        auto* body = world.add();
        body->user = i;
        body->inverseMass = 0;
        body->half[0] = body->half[1] = 1;
        body->sensor = i == 3 || i == 6;
    }
    unsigned pairs[9]{};
    world.step(1.f / 60, [&](const auto& a, const auto& b, const auto&) {
        CHECK(a.user < b.user);
        CHECK(!(pairs[a.user] & (1u << b.user)));
        pairs[a.user] |= 1u << b.user;
    });
    for (unsigned i = 0; i < 9; ++i)
        for (unsigned j = i + 1; j < 9; ++j)
            CHECK(bool(pairs[i] & (1u << j)) == (i == 3 || i == 6 || j == 3 || j == 6));
}

void checkSweep() {
    using S = Fixed16;
    PortableBody<2, S> bodies[5]{};
    unsigned order[]{0, 1, 2, 3, 4};
    int positions[]{4, 2, 1, 2, 3};
    for (unsigned i = 0; i < 5; ++i) bodies[i].position[0] = S(positions[i]);
    PortableSolver<2, S> solver;
    solver.orderByStart(bodies, order, 5);
    unsigned sorted[]{2, 1, 3, 4, 0};
    for (unsigned i = 0; i < 5; ++i) CHECK(order[i] == sorted[i]);
    for (auto n : {S{}, S(-32767), S(.125f), S(32767)}) {
        S v[]{S{}, n};
        CHECK(contact::normalize(v) == contact::magnitude(n));
        CHECK(v[0] == S{} && v[1] == (n == S{} ? S{} : n < S{} ? S(-1) : S(1)));
    }
}

int main() {
    checkSweep();
    checkStaticSensors();
    checkLayers<float>();
    checkLayers<Fixed16>();
    static_assert((Fixed16(10000) * Fixed16(10000)).raw() == 2147483647);
    static_assert(squareRoot(Fixed16(4)) == Fixed16(2));
    checkWorld<2, float>();
    checkWorld<3, float>();
    checkWorld<2, double>();
    checkWorld<3, double>();
    checkWorld<2, Fixed16>();
    checkWorld<3, Fixed16>();
}
