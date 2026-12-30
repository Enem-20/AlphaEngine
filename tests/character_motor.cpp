#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/CharacterMotorSystem.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
bool near(float a, float b, float epsilon = .003f) { return std::abs(a - b) <= epsilon; }

void footprints() {
    using motor::Footprint;
    auto obstacle = Footprint::sweep({}, {}, .5f);
    CHECK(obstacle.intersects(Footprint::sweep({-2, 1, 0}, {2, 1, 0}, .25f)));
    CHECK(obstacle.intersects(Footprint::sweep({1, 0, -1}, {1, 0, 1}, .5f)));
    CHECK(!obstacle.intersects(Footprint::sweep({-2, 0, -2}, {2, 0, -2}, .5f)));
    CHECK(obstacle.intersects(Footprint::sweep({1.e20f, 0, 0}, {1.e20f, 0, 0}, .5f)));
    // The union of the snapshots at both ends of a drive must cover
    // everything the original continuous sweep did, including overflow.
    const Vec3 from{-.003f, 0, -3};
    for (float x : {-1.e20f, -1.f, -0.f, .12f, 18.f, 1.e20f}) {
        const Vec3 to{x, 1, 2};
        const auto moving = Footprint::sweep(from, to, .35f);
        const auto combined = Footprint::sweep(from, from, .35f).include(Footprint::sweep(to, to, .35f));
        CHECK(combined.left == moving.left && combined.right == moving.right);
        CHECK(combined.front == moving.front && combined.back == moving.back);
    }
}

void controls() {
    CharacterMotor motor;
    Vec3 feet{};
    Collider3D floor[]{Collider3D::box({0, -.5f, 0}, {30, .5f, 30}, 1)};
    Queries3D world(floor);
    CHECK(motor.valid() && !motor.initialized);
    CHECK(!CharacterMotor{.gravity = -1}.valid() && !CharacterMotor{.maxFallSpeed = 0}.valid());
    motor.drive(1, -1, true);
    CHECK(near(query::length(motor.desiredVelocity), motor.speed));
    CHECK_ERROR(motor.step(world, feet, -.1f));
    CHECK_ERROR(motor.step(world, feet, .1f, {.radius = 0}));
    MUST(motor.step(world, feet, 0));
    CHECK(!motor.initialized && motor.jumpRequested);
    MUST(motor.step(world, feet, .1f));
    CHECK(motor.initialized && !motor.jumpRequested && !motor.grounded);
    CHECK(feet.y > .4f && near(motor.velocity.x, motor.desiredVelocity.x) && feet.z < 0);
    const float upward = motor.verticalSpeed;
    motor.drive(0, 0, true);
    MUST(motor.step(world, feet, .1f));
    CHECK(motor.verticalSpeed < upward && !motor.jumpRequested);
    for (unsigned i = 0; i < 15; ++i) MUST(motor.step(world, feet, .1f));
    CHECK(motor.grounded && near(feet.y, .001f) && motor.ground == 1 && near(motor.groundNormal.y, 1));
    CHECK(!motor.verticalSpeed && near(motor.velocity.y, 0));

    motor.maxFallSpeed = 2;
    motor.obstacles = 2;
    MUST(motor.step(world, feet, 1));
    CHECK(!motor.grounded && !motor.ground && near(motor.verticalSpeed, -2));
    MUST(motor.step(world, feet, 1));
    CHECK(near(motor.velocity.y, -2));
}

void collision() {
    Collider3D shapes[]{
        Collider3D::box({0, -.5f, 0}, {10, .5f, 10}, 1),
        Collider3D::box({2, .125f, 0}, {1, .125f, 1}, 2),
        Collider3D::box({3, 1, 0}, {.05f, 1, 1}, 3)
    };
    SpatialStorage<3> storage;
    const IndexedQueries3D world(shapes, SpatialIndex(storage), [](unsigned) { return false; });
    CharacterMotor motor;
    motor.drive(1, 0);
    Vec3 feet{};
    bool stepped{};
    for (unsigned i = 0; i < 48; ++i) {
        const auto previous = feet;
        MUST(motor.step(world, feet, 1.f / 120));
        stepped |= motor.stepped;
        CHECK(feet.x - previous.x < .034f);
        CHECK(near(motor.velocity.x, (feet.x - previous.x) * 120));
    }
    CHECK(stepped && motor.grounded && motor.ground == 2 && near(feet.y, .251f) && feet.x > 1.1f);
    motor.addRootMotion({.05f, 0, 0});
    motor.addRootMotion({.1f, 0, 0});
    auto before = feet;
    MUST(motor.step(world, feet, .1f));
    CHECK(near(feet.x, before.x + .15f) && !motor.hasRootMotion && !motor.rootMotion.x);
    motor.addRootMotion({});
    MUST(motor.step(world, feet, .1f));
    CHECK(near(motor.velocity.x, 0));
    motor.addRootMotion({20, 0, .4f});
    MUST(motor.step(world, feet, .1f));
    CHECK(motor.hitWall && feet.x < 2.601f && near(feet.z, .4f) && motor.velocity.x < 20);
    MUST(motor.step(world, feet, .1f));
    CHECK(motor.hitWall && near(motor.velocity.x, 0, .02f));

    Collider3D low[]{shapes[0], Collider3D::box({0, 2.2f, 0}, {3, .2f, 3}, 4)};
    motor = {};
    feet = {};
    motor.drive(0, 0, true);
    MUST(motor.step(Queries3D(low), feet, .2f));
    CHECK(motor.hitCeiling && !motor.verticalSpeed && feet.y < .201f);
    MUST(motor.step(Queries3D(low), feet, .1f));
    CHECK(motor.velocity.y < 0);

    Collider3D ramp[]{Collider3D::box({}, {10, .1f, 3})};
    ramp[0].rotation.z = 30;
    motor = {};
    feet = {0, 1, 0};
    for (unsigned i = 0; i < 120; ++i) MUST(motor.step(Queries3D(ramp), feet, 1.f / 60));
    CHECK(motor.grounded && near(feet.x, 0) && near(motor.velocity.x, 0));
    motor.drive(1, 0);
    before = feet;
    MUST(motor.step(Queries3D(ramp), feet, .1f));
    CHECK(motor.grounded && feet.y > before.y && feet.x > 0);
}

struct Scene {};
void platforms(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    CharacterMotorSystem<2, 2> system;
    static_assert(sizeof(system) < 100);
    Scene scene;
    MUST(system.update(game, scene, .1f));
    CHECK(!system.active());
    auto* lift = MUST(game.createObject("Lift"));
    const auto base = lift->id();
    lift->transform() = {{0, -.5f, 0}, {}, {6, 1, 6}};
    MUST(lift->addComponent(RigidBody3D{.fixed = true}));
    auto* actor = MUST(game.createObject("Player"));
    const auto player = actor->id();
    actor->transform().position.x = 1;
    auto* motor = MUST(actor->addComponent<CharacterMotor>());
    MUST(actor->addComponent(CharacterController3D{.radius = .25f, .height = 1.6f}));
    auto tick = [&] { MUST(system.update(game, scene, .1f)); };
    tick();
    CHECK(system.active() == 1 && motor->ground == base && motor->attached);
    lift->transform().position.y += .4f;
    lift->transform().rotation.y = 90;
    tick();
    auto position = actor->transform().position;
    CHECK(near(position.x, 0) && near(position.y, .401f) && near(position.z, -1));
    CHECK(near(motor->velocity.y, 4) && near(motor->verticalSpeed, 0));
    auto saved = MUST(game.serializeGame());
    MUST(game.deserializeGame(saved));
    actor = game.findObject(player);
    lift = game.findObject(base);
    motor = actor->getComponent<CharacterMotor>();
    CHECK(motor->attached && motor->ground == base);
    lift->transform().position = {1, -.6f, 0};
    tick();
    CHECK(near(actor->transform().position.x, 1) && near(actor->transform().position.y, -.099f));
    auto* wall = MUST(game.createObject("Wall"));
    wall->transform() = {{2, 1, 0}, {}, {.1f, 3, 6}};
    MUST(wall->addComponent(RigidBody3D{.fixed = true}));
    lift->transform().position.x += 2;
    tick();
    CHECK(motor->hitWall && near(actor->transform().position.x, 1.7f));
    motor->drive(0, 0, true);
    tick();
    CHECK(!motor->attached && !motor->grounded);
    lift->transform().position.x -= 2;
    tick();
    CHECK(near(actor->transform().position.x, 1.7f));
    for (unsigned i = 0; i < 12; ++i) tick();
    CHECK(motor->ground == base);
    motor->drive(0, 0, true);
    MUST(game.destroyObject(base));
    tick();
    CHECK(!motor->grounded && motor->velocity.y < 0);
    actor->setActive(false);
    tick();
    CHECK(!system.active());
    actor->setActive(true);
    MUST(actor->removeComponent<CharacterMotor>());
    tick();
    CHECK(!system.active());
}

void queries(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    struct Level {
        struct Physics {
            unsigned reads{};
            Queries3D queries3D() { ++reads; return Queries3D({}); }
        } physics;
    } scene;
    CharacterMotorSystem<2, 1> system;
    MUST(system.update(game, scene, .1f));
    CHECK(!scene.physics.reads);
    auto* first = MUST(game.createObject("first"));
    auto* second = MUST(game.createObject("second"));
    auto* a = MUST(first->addComponent(CharacterMotor{.gravity = 0}));
    auto* b = MUST(second->addComponent(CharacterMotor{.gravity = 0}));
    second->transform().position.x = 2;
    a->drive(1, 0);
    b->drive(-1, 0);
    MUST(system.update(game, scene, 1));
    CHECK(scene.physics.reads == 1 && system.active() == 2);
    CHECK(a->hitWall && b->hitWall && near(second->transform().position.x - first->transform().position.x, .7f));
    CharacterMotorSystem<1, 1> tiny;
    CHECK_ERROR(tiny.step(game, .1f, Queries3D({})));
    b->gravity = -1;
    CHECK_ERROR(system.update(game, scene, .1f));
    CHECK_ERROR(system.update(game, scene, -.1f));
    CHECK(scene.physics.reads == 1);
}

void automaticQueries(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    CharacterMotorSystem<> system;
    Scene scene;
    auto* actor = MUST(game.createObject("Runner"));
    auto* motor = MUST(actor->addComponent<CharacterMotor>());
    auto* floor = MUST(game.createObject("Floor"));
    floor->transform() = {{0, -.5f, 0}, {}, {16, 1, 16}};
    MUST(floor->addComponent(RigidBody3D{.fixed = true}));
    auto* wall = MUST(game.createObject("Wall"));
    wall->transform() = {{2, 1, 0}, {0, 10, 0}, {.1f, 2, 6}};
    MUST(wall->addComponent(RigidBody3D{.fixed = true}));
    Collider3D forms[2];
    CHECK(forms[0].capture(*floor) && forms[1].capture(*wall));
    // Compare direct casts with the flat-floor shortcut and the indexed
    // path. A wall is rotated, and the movement ends with a slide.
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass) {
            for (unsigned i = 0; i < 16; ++i) {
                auto* far = MUST(game.createObject("Distant"));
                far->transform().position.x = float(40 + 2 * i);
                MUST(far->addComponent(RigidBody3D{.fixed = true}));
            }
        }
        auto& position = actor->transform().position;
        position = {};
        *motor = {};
        CharacterMotor reference;
        Vec3 feet{};
        for (unsigned i = 0; i < 60; ++i) {
            motor->drive(1, .1f, i == 2);
            reference.drive(1, .1f, i == 2);
            MUST(system.update(game, scene, 1.f / 30));
            MUST(reference.step(Queries3D(forms), feet, 1.f / 30));
            CHECK(query::length(query::sub(position, feet)) < .004f);
            CHECK(motor->hitWall == reference.hitWall && motor->ground == reference.ground);
        }
    }
    CHECK(motor->attached && motor->ground == floor->id());
    MUST(floor->removeComponent<RigidBody3D>());
    floor->transform().position.y += 2;
    motor->drive(0, 0);
    MUST(system.update(game, scene, .1f));
    CHECK(!motor->grounded && !motor->attached && actor->transform().position.y < 0);
}

void wallQueries(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    CharacterMotorSystem<1, 2> system;
    Scene scene;
    auto* actor = MUST(game.createObject("Runner"));
    auto* motor = MUST(actor->addComponent<CharacterMotor>());
    auto* floor = MUST(game.createObject("Lift"));
    auto* wall = MUST(game.createObject("Wall"));
    MUST(floor->addComponent(RigidBody3D{.fixed = true}));
    MUST(wall->addComponent(RigidBody3D{.fixed = true}));
    auto platform = [&](std::uint64_t id) -> const Transform* { return &game.findObject(id)->transform(); };
    auto& position = actor->transform().position;
    CharacterMotor reference;
    Vec3 feet{};
    auto compare = [&] {
        Collider3D forms[2];
        CHECK(forms[0].capture(*floor) && forms[1].capture(*wall));
        MUST(reference.step(Queries3D(forms), feet, 1.f / 60, {}, actor->id(), platform));
        MUST(system.update(game, scene, 1.f / 60));
        CHECK(query::length(query::sub(position, feet)) < .0001f);
        CHECK(query::length(query::sub(motor->velocity, reference.velocity)) < .001f);
        CHECK(motor->hitWall == reference.hitWall && motor->hitCeiling == reference.hitCeiling);
        CHECK(motor->grounded == reference.grounded && motor->ground == reference.ground);
        CHECK(motor->stepped == reference.stepped && motor->blocked == reference.blocked);
    };
    // Against each wall face, walk into contact, slide along it, jump and
    // reverse on a moving floor. The independent query always uses the full cast.
    for (auto axis : {&Vec3::x, &Vec3::z}) {
        auto tangent = axis == &Vec3::x ? &Vec3::z : &Vec3::x;
        for (float sign : {1.f, -1.f}) {
            floor->transform() = {{0, -.5f, 0}, {}, {32, 1, 32}};
            wall->transform() = {{0, 1, 0}, {}, {30, 2, 30}};
            wall->transform().position.*axis = sign;
            wall->transform().scale.*axis = .1f;
            position = feet = {};
            *motor = reference = {};
            unsigned hits{};
            for (unsigned frame = 0; frame < 96; ++frame) {
                const unsigned phase = frame % 32;
                floor->transform().position.y = float(phase < 16 ? phase : 32 - phase) * .005f - .5f;
                Vec3 input{};
                input.*axis = frame % 48 < 24 ? sign : -sign;
                input.*tangent = frame < 48 ? 0 : .2f;
                motor->drive(input.x, input.z, frame == 20);
                reference.drive(input.x, input.z, frame == 20);
                compare();
                hits += motor->hitWall;
            }
            CHECK(hits > 10);
        }
    }
    // A ceiling and the rounded edge of a narrow wall must retain the
    // same contact and slide results as the general solver.
    wall->transform() = {{0, 2.2f, 0}, {}, {4, .2f, 4}};
    position = feet = {};
    *motor = reference = {};
    motor->addRootMotion({.1f, 3, 0});
    reference.addRootMotion({.1f, 3, 0});
    compare();
    CHECK(motor->hitCeiling);
    wall->transform() = {{1, 1, 0}, {}, {.1f, 2, 1}};
    position = feet = {0, 0, .7f};
    *motor = reference = {};
    motor->addRootMotion({2, 0, 0});
    reference.addRootMotion({2, 0, 0});
    compare();
    CHECK(motor->hitWall && position.z > .7f);
}

void surfaces(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    Scene scene;
    CharacterMotorSystem<> system;
    auto* floor = MUST(game.createObject("Mesh"));
    MUST(floor->addComponent<MeshCollider3D>());
    auto* actor = MUST(game.createObject("Actor"));
    actor->transform().position.y = 1;
    auto* motor = MUST(actor->addComponent<CharacterMotor>());
    CHECK_ERROR(system.update(game, scene, .1f));
    CHECK(!motor->initialized && actor->transform().position.y == 1);
    auto* mesh = MUST(floor->addComponent<Drawable>());
    MUST(mesh->addVertex(-5, 0, -5, 0, 0));
    MUST(mesh->addVertex(0, 0, 5, 0, 0));
    MUST(mesh->addVertex(5, 0, -5, 0, 0));
    MUST(mesh->addTriangle(0, 1, 2));
    MUST(system.update(game, scene, .5f));
    CHECK(motor->ground == floor->id() && near(actor->transform().position.y, .001f));
    MUST(floor->removeComponent<MeshCollider3D>());
    MUST(floor->addComponent<ConvexCollider3D>());
    MUST(system.update(game, scene, .1f));
    CHECK(motor->ground == floor->id() && near(actor->transform().position.y, .001f));
}
}

int main(int, char** argv) {
    footprints();
    controls();
    collision();
    platforms(argv[0]);
    queries(argv[0]);
    automaticQueries(argv[0]);
    wallQueries(argv[0]);
    surfaces(argv[0]);
}
