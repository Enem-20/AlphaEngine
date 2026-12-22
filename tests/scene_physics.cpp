#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/ScenePhysics.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

template<class Body> void checkBody(bool spatial) {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    ScenePhysics scene;
    auto* object = MUST(runtime.createObject("body"));
    Body initial;
    initial.gravity = 0;
    initial.vx = 1;
    MUST(object->addComponent(initial));
    auto& body = *object->getComponent<Body>();
    CHECK(scene.add(0, *object, spatial, 1, 1));
    auto tick = [&] { scene.advance(1.f/60, [&](unsigned) { return object; }, [](float) {}); };
    auto& x = object->transform().position.x;
    tick();
    CHECK(x > 0);
    object->setActive(false);
    x = 42;
    tick();
    CHECK(x == 42);
    object->setActive(true);
    body.fixed = true;
    tick();
    CHECK(x == 42);
    body.fixed = false;
    body.vx = -2;
    tick();
    CHECK(x < 42);
    x = 17;
    body.vx = 4;
    tick();
    CHECK(x > 17 && x < 20);
    MUST(object->removeComponent<Body>());
    tick();
    tick();
    MUST(object->addComponent(initial));
    CHECK(scene.add(0, *object, spatial, 1, 1));
    tick();
}

int main() {
#if ALPHA_PHYSICS_2D
    checkBody<RigidBody2D>(false);
#endif
#if ALPHA_PHYSICS_3D
    checkBody<RigidBody3D>(true);
#endif
}
