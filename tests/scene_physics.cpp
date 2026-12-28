#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/PhysicsReplacement.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

template<class Body> void checkBody(bool spatial) {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    ScenePhysics scene;
    auto* object = MUST(runtime.createObject("body"));
    Body initial;
    if constexpr (std::is_same_v<Body, RigidBody3D>) {
        initial.capsule = true;
        MUST(object->addComponent(ColliderSize{1, 2, 1}));
    }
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
    auto find = [&](unsigned) { return object; };
    CHECK(scene.reconcile(MUST(runtime.membershipRevision()), 1, find));
    CHECK(scene.add(0, *object, spatial, 1, 1));
    x = 0;
    tick();
    CHECK(x > 0 && x < 1);
    MUST(object->removeComponent<Body>());
    CHECK(scene.reconcile(MUST(runtime.membershipRevision()), 1, find));
    x = 14;
    tick();
    CHECK(x == 14);
}

int main() {
#if ALPHA_PHYSICS_2D && ALPHA_PHYSICS_3D
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* both = MUST(runtime.createObject("both"));
    MUST(both->addComponent(RigidBody2D{}));
    MUST(both->addComponent(RigidBody3D{}));
    auto find = [&](unsigned) { return both; };
    for (auto space : {BodySpace::Flat, BodySpace::Solid, BodySpace::None}) {
        ScenePhysics physics;
        CHECK(physics.append(0, *both, space, 1, 1));
        CHECK(physics.reconcile(1, 1, find, [space](unsigned) { return space; }));
        CHECK(physics.flat.contains(0) == (space == BodySpace::Flat));
        CHECK(physics.solid.contains(0) == (space == BodySpace::Solid));
        if (space == BodySpace::None) continue;
        CHECK(physics.append(0, *both, space, 1, 1));
        CHECK(!physics.append(0, *both, space == BodySpace::Flat ? BodySpace::Solid : BodySpace::Flat, 1, 1));
        CHECK(physics.reconcile(2, 1, find));
        CHECK(physics.flat.contains(0) == (space == BodySpace::Flat));
        CHECK(physics.solid.contains(0) == (space == BodySpace::Solid));
    }
    ScenePhysics physics;
    auto space = BodySpace::Solid;
    auto choose = [&](unsigned) { return space; };
    CHECK(physics.reconcile(1, 1, find, choose, 1));
    CHECK(physics.solid.contains(0));
    space = BodySpace::Flat;
    CHECK(physics.reconcile(1, 1, find, choose, 2));
    CHECK(physics.flat.contains(0) && !physics.solid.contains(0));
    space = BodySpace::None;
    CHECK(physics.reconcile(1, 1, find, choose));
    CHECK(!physics.flat.contains(0) && !physics.solid.contains(0));
    CHECK(physics.reconcile(1, 1, find));
    CHECK(physics.flat.contains(0) && !physics.solid.contains(0));
    auto populate = [&](ScenePhysics& next) -> Status {
        if (!next.append(0, *both, BodySpace::Solid, 1, 1)) return fail("Cannot add test body");
        return {};
    };
    {
        PhysicsReplacement change(physics);
        CHECK_ERROR(change.stage(0, 1, true, [&](ScenePhysics& next) -> Status {
            MUST(populate(next));
            return fail("Rejected body");
        }));
        CHECK(physics.flat.contains(0) && !physics.solid.contains(0));
        MUST(change.stage(0, 1, true, populate));
        CHECK(!physics.flat.contains(0) && physics.solid.contains(0));
        CHECK_ERROR(change.stage(0, 1, true, populate));
    }
    CHECK(physics.flat.contains(0) && !physics.solid.contains(0));
    {
        PhysicsReplacement change(physics);
        MUST(change.stage(0, 1, true, populate));
        change.commit();
    }
    CHECK(!physics.flat.contains(0) && physics.solid.contains(0));
    CHECK(physics.reconcile(1, 0, find));
    CHECK(!physics.solid.contains(0));
    CHECK(!physics.flat.contains(0));
#endif
#if ALPHA_PHYSICS_2D
    checkBody<RigidBody2D>(false);
#endif
#if ALPHA_PHYSICS_3D
    checkBody<RigidBody3D>(true);
#endif
}
