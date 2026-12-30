#include "Check.hpp"
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#include <Alpha/Engine/AnimationActor.hpp>
#include <Alpha/Engine/CharacterMotorSystem.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
#include <Alpha/Engine/PortableScene.hpp>
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
bool near(float a, float b) { return std::abs(a - b) < .0001f; }

void schedule() {
    AdaptiveView view({}, Camera3D{}, 1, 2);
    AdaptiveUpdate rate;
    CHECK(rate.valid());
    CHECK(!AdaptiveUpdate{.nearDistance = 25}.valid());
    CHECK(!AdaptiveUpdate{.farInterval = 0}.valid());
    CHECK(!AdaptiveUpdate{.hiddenInterval = 0}.valid());
    const Vec3 behind{0, 0, 40}, ahead{0, 0, -40};
    rate.schedule(&view, behind, 1, 1, 2);
    CHECK(!rate.visible && rate.due && rate.interval == 6);
    unsigned count{};
    for (unsigned tick = 2; tick <= 61; ++tick) {
        rate.schedule(&view, behind, 1, tick, 2);
        count += rate.due;
    }
    CHECK(count == 10);
    rate.schedule(&view, ahead, 1, 62, 2);
    CHECK(rate.visible && rate.due && rate.interval == 2);
    rate.schedule(&view, ahead, 1, 63, 2);
    CHECK(rate.visible && rate.due);
    rate.schedule(&view, ahead, 1, 64, 2);
    CHECK(rate.visible && !rate.due);
    rate.schedule(&view, ahead, 1, 65, 1);
    CHECK(!rate.visible && rate.due);
    rate.schedule(&view, ahead, 1, 68, 1);
    CHECK(rate.due);
    rate.schedule(&view, {0, 0, 7}, 1, 69);
    CHECK(rate.due && rate.interval == 1);
    rate.schedule(nullptr, behind, 1, 70);
    CHECK(rate.due && rate.interval == 1);
    rate.enabled = false;
    rate.schedule(&view, behind, 1, 71);
    CHECK(rate.due && rate.interval == 1);
    const Vec3 camera{5, 3, -2};
    for (Vec3 orientation : {Vec3{}, Vec3{10, 80, 0}}) {
        AdaptiveView test({{}, orientation}, {}, 1.5f);
        test.moveTo(camera);
        CameraFrustum reference({camera, orientation}, {}, 1.5f, 1000);
        for (int x = -50; x <= 50; x += 5)
            for (int z = -50; z <= 50; z += 5) {
                const Vec3 point{float(x), 0, float(z)};
                CHECK(test.visible(point, 1, 1) == reference(SpatialBounds::around(point, {1, 1, 1})));
            }
    }
}

struct Level {
    GameObject* entries[4];
    int selected{};
    struct { unsigned width{640}, height{480}; } view;
    GameObject* object(Runtime&, unsigned i) const { return entries[i]; }
    int camera(Runtime&) const { return selected; }
    unsigned objectCount() const { return 4; }
    unsigned revision() const { return 1; }
};

void motors(char* exe, bool indexed) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, exe));
    auto* eye = MUST(game.createObject("Eye"));
    MUST(eye->addComponent<Camera3D>());
    eye->transform().position.z = -50;
    auto* floor = MUST(game.createObject("Floor"));
    floor->transform() = {{0, -.5f, 0}, {}, {20, 1, 20}};
    MUST(floor->addComponent(RigidBody3D{.fixed = true}));
    auto* wall = MUST(game.createObject("Wall"));
    wall->transform() = {{1, 1, 0}, {}, {.1f, 3, 10}};
    MUST(wall->addComponent(RigidBody3D{.fixed = true}));
    if (indexed) {
        for (unsigned i = 0; i < 16; ++i) {
            auto* box = MUST(game.createObject("Scenery"));
            box->transform().position = {40 + float(i), 0, 0};
            MUST(box->addComponent(RigidBody3D{.fixed = true}));
        }
    }
    auto* a = MUST(game.createObject("Full"));
    auto* b = MUST(game.createObject("Adaptive"));
    auto* full = MUST(a->addComponent<CharacterMotor>());
    auto* adaptive = MUST(b->addComponent<CharacterMotor>());
    auto* rate = MUST(b->addComponent<AdaptiveUpdate>());
    b->transform().position.z = 3;
    Level level{{eye, floor, a, b}};
    AdaptiveUpdateSystem scheduler;
    CharacterMotorSystem<2, 18> system;
    constexpr float dt = 1.f / 60;
    CHECK_ERROR(scheduler.update(game, level, -1));
    MUST(scheduler.update(game, level, 0));
    CHECK(!rate->frame);
    unsigned skipped{};
    bool wallHit{}, jumped{};
    for (unsigned i = 0; i < 160; ++i) {
        floor->transform().position.y = -.5f + .01f * float(i % 12);
        if (i == 24) wall->transform().position.x = 4;
        if (i == 125) floor->transform().rotation.z = 2;
        if (i == 140) floor->setActive(false);
        full->drive(1, 0, i == 33);
        adaptive->drive(1, 0, i == 33);
        if (i == 29) {
            full->addRootMotion({.3f, 0, 0});
            adaptive->addRootMotion({.3f, 0, 0});
        }
        MUST(scheduler.update(game, level, dt));
        skipped += !rate->due;
        MUST(system.update(game, level, dt));
        auto p = a->transform().position, q = b->transform().position;
        CHECK(near(p.x, q.x) && near(p.y, q.y));
        CHECK(near(full->velocity.x, adaptive->velocity.x) && near(full->velocity.y, adaptive->velocity.y));
        CHECK(full->grounded == adaptive->grounded && full->ground == adaptive->ground);
        CHECK(full->hitWall == adaptive->hitWall && full->blocked == adaptive->blocked);
        CHECK(!adaptive->hasRootMotion && !adaptive->jumpRequested);
        wallHit |= adaptive->hitWall;
        jumped |= adaptive->verticalSpeed > 0;
    }
    CHECK(skipped > 120 && wallHit && jumped && !adaptive->grounded);
    eye->transform().rotation.y = 180;
    MUST(scheduler.update(game, level, dt));
    CHECK(rate->visible && rate->due && rate->interval == 2);
    level.selected = -1;
    MUST(scheduler.update(game, level, dt));
    CHECK(rate->due && rate->interval == 1);
    auto* npc = MUST(b->addComponent<AI::Npc>());
    npc->traversing = true;
    npc->velocity = {1, 2, 3};
    adaptive->drive(1, 0, true);
    adaptive->addRootMotion({20, 0, 0});
    auto start = b->transform().position;
    MUST(system.update(game, level, dt));
    CHECK(near(start.x, b->transform().position.x) && near(start.y, b->transform().position.y));
    CHECK(!adaptive->ground && !adaptive->jumpRequested && !adaptive->hasRootMotion &&
          adaptive->velocity.y == 2 && !adaptive->attached);
}

void perception(char* exe) {
    using namespace AI;
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, exe));
    struct Scene {} scene;
    NpcSystem<2, 2, 8, 2> system;
    auto* actor = MUST(game.createObject("Guard"));
    auto* npc = MUST(actor->addComponent<Npc>());
    auto* policy = MUST(actor->addComponent<AdaptiveUpdate>());
    policy->due = false;
    auto* route = MUST(actor->addComponent<Patrol>());
    route->count = 1;
    route->points[0] = {10, 0, 0};
    auto* other = MUST(game.createObject("Bell"));
    auto* target = MUST(other->addComponent<NpcTarget>());
    other->transform().position = {-100, 0, 0};
    npc->perception.remember = .15f;
    MUST(system.update(game, scene, .1f));
    CHECK(!npc->focus && npc->mode == Npc::Mode::Patrol && actor->transform().position.x > 0);
    CHECK(system.reducedDecisions() == 1);
    other->transform().position.x = -2;
    target->noise = 5;
    MUST(system.update(game, scene, .1f));
    CHECK(npc->focus.sense == Observation::Sound);
    CHECK(!system.reducedDecisions());
    target->noise = 0;
    other->transform().position.x = -100;
    MUST(system.update(game, scene, .1f));
    CHECK(npc->focus.sense == Observation::Memory);
    MUST(system.update(game, scene, .1f));
    CHECK(!npc->focus && npc->mode == Npc::Mode::Patrol);

    // A reduced decision checks the entire stride. When the wall moves
    // away, the patrol can resume without incurring a failed-path delay.
    auto& position = actor->transform().position;
    position = {};
    Collider3D wall[]{Collider3D::box({.5f, 1, 0}, {.1f, 1, 2}, 99)};
    for (unsigned i = 0; i < 3; ++i)
        MUST(system.update(game, scene, .1f, Queries3D(wall)));
    CHECK(system.reducedDecisions() == 1 && near(position.x, .1f) && near(position.z, 0));
    policy->due = true;
    MUST(system.update(game, scene, .1f));
    CHECK(position.x > .2f && !system.reducedDecisions());
}

void animation(char* exe) {
    using namespace Animation;
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, exe));
    auto* actor = MUST(game.createObject("Actor"));
    auto* rate = MUST(actor->addComponent<AdaptiveUpdate>());
    Animator settings{"Test"};
    static constexpr Rig::Bone bones[]{{"Root", -1}};
    static constexpr Animation::Key keys[]{{0, 0, Curve::Linear}, {1, 2}};
    static constexpr Rig::Track tracks[]{{0, Channel::X, keys}};
    static constexpr Rig::Clip clips[]{{"Loop", 1, true, tracks}, {"End", 1, false, tracks}};
    Rig rig{.spatial = true, .bones = bones, .clips = clips};
    Character catalog[]{{"Test", rig, {}}};
    actors::Instance instance;
    MUST(instance.bind(catalog, settings));
    auto step = [&](float dt) { MUST(instance.prepare(settings, *actor, dt)); };
    step(.1f);
    rate->visible = rate->due = false;
    step(.1f);
    step(.1f);
    CHECK(instance.playback.deferred && !instance.playback.sampled);
    CHECK(near(instance.playback.controller.player.time, .3f) && near(instance.pose()[0].local.position.x, .2f));
    settings.playing = false;
    step(.1f);
    CHECK(near(instance.pose()[0].local.position.x, .6f));
    settings.playing = true;
    rate->visible = true;
    rate->interval = 3;
    step(.02f);
    CHECK(!instance.playback.deferred && instance.playback.endpoint > 0);
    CHECK(near(instance.pose()[0].world.origin.x, .64f));
    rate->due = true;
    step(.02f);
    CHECK(near(instance.pose()[0].world.origin.x, .68f));
    rate->visible = rate->due = false;
    settings.clip = 1;
    step(.4f);
    CHECK(near(instance.pose()[0].local.position.x, .8f));
    step(.7f);
    CHECK(!instance.playback.controller.player.playing && near(instance.pose()[0].local.position.x, 2));
    rig.motionRoot = 0;
    settings.clip = 0;
    step(.1f);
    step(.1f);
    CHECK(near(actor->transform().position.x, .4f));
    CHECK(near(instance.pose()[0].world.origin.x, 0));
    step(1.3f);
    CHECK(near(actor->transform().position.x, 3));
    // A shared step must not copy an actor's age, visibility or pause state.
    Playback other;
    other.started = true;
    other.controller.player = instance.playback.controller.player;
    other.controller.player.elapsed = 10;
    StrideSample sample;
    Pose joints[1]{};
    CHECK(instance.playback.reuse(rig,settings,.2f,instance.pose(),{},nullptr,&sample));
    CHECK(sample.rig==&rig);
    CHECK(other.reuse(rig,settings,.2f,joints,{},rate,&sample));
    CHECK(other.deferred && !other.sampled && !instance.playback.deferred);
    CHECK(near(other.controller.player.elapsed,10.2f));
    CHECK(other.controller.player.time==instance.playback.controller.player.time);
    CHECK(other.controller.delta.x==instance.playback.controller.delta.x);
    other.controller.player.time = sample.time;
    CHECK(other.reuse(rig,settings,.45f,joints,{},nullptr,&sample));
    CHECK(near(other.controller.delta.x,.9f));
    other.controller.player.time = sample.time;
    settings.speed = -1;
    CHECK(other.reuse(rig,settings,.45f,joints,{},nullptr,&sample));
    CHECK(near(other.controller.delta.x,-.9f));
    other.controller.player.playing = false;
    CHECK(!other.reuse(rig,settings,.45f,joints,{},nullptr,&sample));
}

void rigid(char* exe) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, exe));
    auto* wall = MUST(game.createObject("Wall"));
    auto* rb = MUST(wall->addComponent(RigidBody3D{.fixed = true}));
    MUST(wall->addComponent<AdaptiveUpdate>())->due = false;
    PortableLayer<3, RigidBody3D, float> layer;
    CHECK(layer.add(0, wall->transform(), *rb, 0, 0));
    auto find = [&](unsigned) { return wall; };
    layer.tick(.1f, find);
    wall->transform().position.x = 2;
    rb->friction = .7f;
    layer.tick(.1f, find);
    CHECK(layer.at(0).position[0] == 2 && layer.at(0).friction == .7f);
    rb->fixed = false;
    rb->vx = 3;
    layer.tick(.1f, find);
    CHECK(near(wall->transform().position.x, 2.3f) && wall->transform().position.y < 0);
}
}

int main(int, char** argv) {
    schedule();
    motors(argv[0], false);
    motors(argv[0], true);
    perception(argv[0]);
    animation(argv[0]);
    rigid(argv[0]);
}
