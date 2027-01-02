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
    body.vx = 0;
    for (unsigned i = 0; i < 120; ++i) tick();
    const float resting = x;
    tick();
    CHECK(x == resting);
    body.vx = 2;
    tick();
    CHECK(x > resting);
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

#if ALPHA_PHYSICS_3D && (!ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS)
void checkSurfaces() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    ScenePhysics physics;
    auto* ball = MUST(runtime.createObject("ball"));
    auto* surface = MUST(runtime.createObject("wall"));
    MUST(ball->addComponent(RigidBody3D{.sphere=true, .gravity=false}));
    MUST(ball->addComponent(ContinuousCollision{}));
    ball->transform().scale = {.4f,.4f,.4f};
    MUST(surface->addComponent(RigidBody3D{.fixed=true}));
    surface->transform().scale = {5,5,.1f};
    unsigned ids[]{73,18};
    bool swapped{}, unloaded{};
    auto find = [&](unsigned i){ return i == unsigned(swapped) ? ball : (unloaded ? nullptr : surface); };
    auto tick = [&] {
        CHECK(physics.reconcile(MUST(runtime.membershipRevision()),2,find));
        return physics.simulate(1.f/60,2,find,[](float){},runtime,1.f/60,1,ids);
    };
    auto fire = [&] {
        ball->transform().position = {0,0,.8f};
        ball->getComponent<RigidBody3D>()->vz = -96;
        MUST(tick());
        CHECK(ball->transform().position.z > .19f && ball->transform().position.z < .3f);
        CHECK(ball->getComponent<RigidBody3D>()->vz > -.01f);
    };
    fire();
    MUST(surface->addComponent(MeshCollider3D{}));
    CHECK_ERROR(tick()); // no mesh
    Drawable d;
    MUST(d.addVertex(-1,-1,0,0,0));
    MUST(d.addVertex(1,-1,0,1,0));
    MUST(d.addVertex(0,1,0,0,1));
    MUST(d.addTriangle(0,1,2));
    MUST(surface->addComponent(std::move(d)));
    fire();
    CHECK(!physics.solid.contains(1)); // no box proxy over triangle gaps
    MUST(ball->removeComponent<ContinuousCollision>());
    MUST(surface->removeComponent<MeshCollider3D>());
    MUST(surface->addComponent(ConvexCollider3D{}));
    fire();
    MUST(surface->removeComponent<ConvexCollider3D>());
    MUST(surface->removeComponent<RigidBody3D>());
    MUST(ball->addComponent(Joint3D{.kind=Joint3D::Fixed,.connected=18,.targetX=4}));
    MUST(tick());
    CHECK(std::abs(ball->transform().position.x - 4) < .001f);
    swapped = true;
    std::swap(ids[0],ids[1]);
    surface->transform().position.x = 2;
    unloaded = true;
    MUST(tick());
    CHECK(std::abs(ball->transform().position.x - 4) < .001f);
    unloaded = false;
    MUST(tick());
    CHECK(std::abs(ball->transform().position.x - 6) < .001f);
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    unsigned lookups{};
    auto indexed = [&] {
        return physics.simulate(1.f/60, 2, find, [](float){}, runtime, 1.f/60, 1, ids, AutomaticBodySpace{},
                                [&](unsigned id) {
            ++lookups;
            return id == ids[0] ? 0u : 2u;
        });
    };
    surface->transform().position.x = 3;
    MUST(indexed());
    CHECK(lookups && std::abs(ball->transform().position.x - 7) < .001f);
#endif
    ball->getComponent<Joint3D>()->connected = 2;
    CHECK_ERROR(tick());
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    CHECK_ERROR(indexed());
#endif
}
#endif

#if ALPHA_PHYSICS_2D && (!ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS)
void checkFlatConstraints() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    ScenePhysics physics;
    physics.pixelsPerUnit(16);
    auto* disk = MUST(runtime.createObject("disk"));
    auto* wall = MUST(runtime.createObject("wall"));
    auto find = [&](unsigned i) { return i ? wall : disk; };
    auto tick = [&] {
        CHECK(physics.reconcile(MUST(runtime.membershipRevision()),2,find));
        MUST(physics.simulate(1.f/60,2,find,[](float){},runtime,1.f/60,16));
    };
    disk->transform().position = {-12,0,7};
    MUST(disk->addComponent(RigidBody2D{.circle=true,.gravity=0,.vx=90}));
    MUST(disk->addComponent(ContinuousCollision{}));
    MUST(disk->addComponent(ColliderSize{4,4}));
    MUST(wall->addComponent(RigidBody2D{.fixed=true}));
    MUST(wall->addComponent(ColliderSize{1,40}));
    tick();
    CHECK(disk->transform().position.x < -1.9f);
    CHECK(disk->transform().position.z == 7);
    MUST(disk->removeComponent<ContinuousCollision>());
    MUST(disk->addComponent(Joint2D{.kind=Joint2D::Fixed,.connected=int(wall->id()),.targetX=-4}));
    tick();
    CHECK(std::abs(disk->transform().position.x + 4) < .001f);
    CHECK(disk->transform().position.z == 7);
}
#endif

int main() {
#if ALPHA_PHYSICS_2D && (!ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS)
    checkFlatConstraints();
#endif
#if ALPHA_PHYSICS_3D && (!ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS)
    checkSurfaces();
#endif
#if ALPHA_PHYSICS_2D && ALPHA_PHYSICS_3D
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* both = MUST(runtime.createObject("both"));
    MUST(both->addComponent(RigidBody2D{}));
    MUST(both->addComponent(RigidBody3D{}));
    auto find = [&](unsigned) { return both; };
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
    MUST(both->addComponent(Joint2D{.kind=Joint2D::Fixed,.targetX=10}));
    MUST(both->addComponent(Joint3D{.kind=Joint3D::Fixed,.targetX=20}));
#endif
    for (auto space : {BodySpace::Flat, BodySpace::Solid, BodySpace::None}) {
        ScenePhysics physics;
        CHECK(physics.append(0, *both, space, 1, 1));
        CHECK(physics.reconcile(1, 1, find, [space](unsigned) { return space; }));
        CHECK(physics.flat.contains(0) == (space == BodySpace::Flat));
        CHECK(physics.solid.contains(0) == (space == BodySpace::Solid));
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        both->transform().position = {};
        MUST(physics.simulate(1.f/60,1,find,[](float){},runtime,1.f/60,1,{},[space](unsigned){return space;}));
        const auto target = space == BodySpace::Flat ? 10.f : space == BodySpace::Solid ? 20.f : 0.f;
        CHECK(std::abs(both->transform().position.x - target) < .001f);
#endif
        if (space == BodySpace::None) continue;
        CHECK(physics.append(0, *both, space, 1, 1));
        CHECK(!physics.append(0, *both, space == BodySpace::Flat ? BodySpace::Solid : BodySpace::Flat, 1, 1));
        CHECK(physics.reconcile(2, 1, find));
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        MUST(physics.simulate(1.f/60,1,find,[](float){},runtime));
        CHECK(std::abs(both->transform().position.x - target) < .001f);
#endif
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
