#include "Check.hpp"
#include <Alpha/Engine/PhysicsEffects.hpp>
#include <Alpha/Engine/PortableScene.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <limits>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
constexpr float dt = 1.f / 60;
bool near(float a, float b, float epsilon = .002f) { return std::abs(a - b) < epsilon; }

void vehicle(const auto& road) {
    VehicleWheel3D wheels[]{{.mount = {-.7f, 0, -1}, .steering = true},
                             {.mount = {.7f, 0, -1}, .steering = true},
                             {.mount = {-.7f, 0, 1}}, {.mount = {.7f, 0, 1}}};
    Vehicle3D car;
    Transform chassis{{0, .55f, 0}};
    RigidBody3D body{};
    const VehicleInput drive{.throttle = 1};
    CHECK(car.drive(road, chassis, body, wheels, drive, dt, {.ignore = 5}));
    CHECK(!wheels[0].grounded && !body.vy && !body.vz);
    CHECK(car.drive(road, chassis, body, wheels, drive, dt));
    CHECK(wheels[0].grounded && near(wheels[0].compression, .15f));
    CHECK(body.vy > 0 && body.vz < 0 && near(body.vx, 0) && near(car.yawRate, 0));
    Transform visual;
    wheels[0].place(chassis, visual);
    CHECK(near(visual.position.y, .3f) && near(visual.position.x, -.7f));
    CHECK(car.drive(road, chassis, body, wheels, {.brake = 1}, dt));
    CHECK(near(body.vz, 0));
    body.vz = -5;
    CHECK(car.drive(road, chassis, body, wheels, {.steering = .5f}, dt));
    CHECK(wheels[0].turn < 0 && !wheels[2].turn && wheels[0].spin < 0);
    CHECK(body.vx > 0 && car.yawRate < 0 && chassis.rotation.y < 0);
    const auto before = body;
    wheels[3].radius = 0;
    CHECK(!car.drive(road, chassis, body, wheels, drive, dt));
    CHECK(body.vx == before.vx && body.vy == before.vy && body.vz == before.vz);

    wheels[3].radius = .3f;
    chassis = {{0, 3, 0}};
    car = {};
    body = {};
    for (unsigned tick = 0; tick < 180; ++tick) {
        CHECK(car.drive(road, chassis, body, wheels, drive, dt));
        if (!tick) CHECK(!wheels[0].grounded && !body.vz);
        body.vy -= 9.81f * dt;
        chassis.position.y += body.vy * dt;
        chassis.position.z += body.vz * dt;
    }
    CHECK(wheels[0].grounded && near(chassis.position.y, .6f, .025f) && near(body.vy, 0));
    CHECK(chassis.position.z < -10 && near(chassis.rotation.y, 0));
}

void ragdoll() {
    Transform pelvis{{0, 3, 0}}, upper{{1, 3, 0}}, lower{{2, 3, 0}};
    RigidBody3D base{.fixed = true}, thigh{.fixed = true}, shin{.fixed = true};
    Joint3D hinge{.kind = Joint3D::Hinge, .anchorX = -.5f, .targetX = .5f, .minimum = -45, .maximum = 45};
    RagdollPart3D parts[]{{&pelvis, &base}, {&upper, &thigh, 0, hinge}, {&lower, &shin, 1, hinge}};
    Ragdoll3D actor{.iterations = 8};
    parts[2].parent = 2;
    CHECK(!actor.release(parts) && base.fixed && thigh.fixed && shin.fixed);
    parts[2].parent = 1;
    CHECK(actor.release(parts, {1, 0, 0}, 2, {0, -3, 0}));
    CHECK(!base.fixed && !thigh.fixed && !shin.fixed && base.vx == 1 && shin.vx == 1 && shin.vy == -3);
    lower.position.y = 1;
    CHECK(actor.solve(parts, dt));
    CHECK(near(base.vy + thigh.vy + shin.vy, -3));
    CHECK(near(pelvis.position.y + upper.position.y + lower.position.y, 7));
    for (int i : {1, 2}) {
        auto& child = *parts[i].pose;
        auto& parent = *parts[i - 1].pose;
        CHECK(std::abs(child.rotation.z - parent.rotation.z) <= 45.001f);
        auto a = Levels::Basis(child.rotation).shift(child.position, -.5f, 0, 0);
        auto b = Levels::Basis(parent.rotation).shift(parent.position, .5f, 0, 0);
        CHECK(query::length(query::sub(a, b)) < .005f);
    }
    CHECK(lower.rotation.z < 0 && base.vy < 0);
    parts[2].body = &base;
    CHECK(!actor.solve(parts, dt));
}

void fracture() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* shell = MUST(runtime.createObject("crate"));
    shell->transform().position = {1, 2, 3};
    shell->transform().rotation.y = 90;
    MUST(shell->addComponent(RigidBody3D{.vx = 2}));
    auto* a = MUST(runtime.createObject("left"));
    auto* b = MUST(runtime.createObject("right"));
    GameObject* parts[]{a, b};
    a->transform().position.x = -1;
    b->transform().position.x = 1;
    for (auto* piece : parts) piece->setActive(false);
    MUST(a->addComponent(RigidBody3D{.fixed = true}));
    Destructible3D wall;
    auto hit = [&](float damage) { return wall.impact(*shell, parts, damage, {1, 2, 3}, {0, 6, 0}); };
    CHECK_ERROR(hit(std::numeric_limits<float>::quiet_NaN()));
    CHECK(!MUST(hit(30)) && wall.integrity == 70);
    CHECK_ERROR(hit(70)); // second body missing, no partially released pieces
    CHECK(shell->active() && !a->active() && !b->active() && wall.integrity == 70);
    MUST(b->addComponent(RigidBody3D{.density = 2}));
    parts[1] = a;
    CHECK_ERROR(hit(70));
    parts[1] = b;
    CHECK(MUST(hit(70)) && wall.broken());
    CHECK(!shell->active() && a->active() && b->active());
    CHECK(near(a->transform().position.z, 4) && near(b->transform().position.z, 2));
    const auto& left = *a->getComponent<RigidBody3D>();
    const auto& right = *b->getComponent<RigidBody3D>();
    CHECK(!left.fixed && !right.fixed && left.vz > 0 && right.vz < 0);
    CHECK(near(left.vx + 2 * right.vx, 6) && near(left.vy + 2 * right.vy, 6) &&
          near(left.vz + 2 * right.vz, 0));
    CHECK(!MUST(hit(999)));
    PortableLayer<3, RigidBody3D> layer;
    for (unsigned i = 0; i < 2; ++i) {
        auto* obj = parts[i];
        CHECK(layer.add(i, obj->transform(), *obj->getComponent<RigidBody3D>(), 0, 0));
    }
    layer.tick(dt, [&](unsigned i) { return parts[i]; });
    CHECK(a->transform().position.z > 4 && b->transform().position.z < 2);
}

#if !ALPHA_PS1
void serialization(std::string_view format = {}) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* chassis = MUST(game.createObject("chassis"));
    auto* front = MUST(game.createObject("front"));
    auto* torso = MUST(game.createObject("torso"));
    auto* arm = MUST(game.createObject("arm"));
    auto* box = MUST(game.createObject("box"));
    auto* piece = MUST(game.createObject("piece"));
    const auto a = chassis->id(), b = front->id(), c = torso->id(), d = arm->id(), e = box->id(), f = piece->id();
    MUST(chassis->addComponent(Vehicle3D{.yawRate = .5f, .input = {.throttle = .75f}}));
    MUST(front->addComponent(VehicleWheel3D{.spin = 15, .grounded = true, .connected = unsigned(a)}));
    CHECK(MUST(torso->addComponent(Ragdoll3D{}))->trigger({0, 1, 0}, unsigned(d), {2, 0, 0}));
    MUST(arm->addComponent(RagdollBone3D{.root = unsigned(c), .joint = {.kind = Joint3D::Fixed, .connected = int(c)}}));
    CHECK(MUST(box->addComponent(Destructible3D{}))->damage(65, {3, 4, 5}, {0, 2, 0}));
    MUST(piece->addComponent(FracturePiece3D{.connected = unsigned(e)}))->onSceneCreate(*piece);
    const auto data = MUST(game.serializeGame(format));
    MUST(game.destroyObject(f));
    MUST(game.deserializeGame(data, format));
    auto* car = game.findObject(a)->getComponent<Vehicle3D>();
    auto* wheel = game.findObject(b)->getComponent<VehicleWheel3D>();
    auto* actor = game.findObject(c)->getComponent<Ragdoll3D>();
    auto* bone = game.findObject(d)->getComponent<RagdollBone3D>();
    auto* crate = game.findObject(e)->getComponent<Destructible3D>();
    auto* shard = game.findObject(f)->getComponent<FracturePiece3D>();
    CHECK(car && car->yawRate == .5f && car->input.throttle == .75f);
    CHECK(wheel && wheel->connected == a && wheel->spin == 15 && wheel->grounded);
    CHECK(actor && actor->pending && actor->kick.x == 2 && actor->hitId == d);
    CHECK(bone && bone->root == c && bone->joint.kind == Joint3D::Fixed);
    CHECK(crate && crate->pendingDamage == 65 && crate->point.z == 5 && crate->impulse.y == 2);
    CHECK(shard && shard->initialized && shard->connected == e && !game.findObject(f)->active());
}
#endif
} // namespace

int main() {
    Collider3D shapes[]{Collider3D::box({0, -1, 0}, {100, 1, 100}, 5)};
    vehicle(Queries3D(shapes));
    SpatialStorage<1> storage;
    vehicle(IndexedQueries3D(shapes, SpatialIndex(storage), [](unsigned) { return false; }));
    ragdoll();
    fracture();
#if !ALPHA_PS1
    serialization();
#if ALPHA_DOCUMENT_FORMATS && !ALPHA_PACKED_GAME
    serialization("json");
    serialization("cbor");
#endif
#endif
}
