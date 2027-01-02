#include "Check.hpp"
#include <Alpha/Engine/CameraRigSystem.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <limits>

using namespace Alpha::Engine;

namespace {
bool closeEnough(float a, float b) { return std::abs(a - b) < .002f; }

// Use source IDs unrelated to live handles, including across a target respawn.
struct Scene {
    GameObject* items[12]{};
    unsigned ids[12]{};
    struct Level {
        const unsigned* sourceIds;
        unsigned count{};
    } level{ids};

    GameObject& add(Runtime& runtime, unsigned id) {
        const auto i = level.count++;
        ids[i] = id;
        items[i] = MUST(runtime.createObject("test"));
        return *items[i];
    }
    unsigned objectCount() const { return level.count; }
    const auto& currentLevel() const { return level; }
    GameObject* object(Runtime&, unsigned i) const { return items[i]; }
    template<class T> Status each(Runtime&, auto visit) const {
        for (unsigned i = 0; i < level.count; ++i) {
            auto* item = items[i];
            if (!item || !item->active()) continue;
            if (auto* c = item->getComponent<T>())
                if (auto s = visit(i, *item, *c); !s) return s;
        }
        return {};
    }
};

bool looksAt(const GameObject& eye, Vec3 target) {
    using namespace Physics::query;
    const auto back = Levels::Basis(eye.transform().rotation).back;
    const Vec3 delta = sub(target, eye.transform().position);
    return closeEnough(dot(delta, back), -length(delta));
}

void follow(Runtime& game) {
    Scene scene;
    auto& eye = scene.add(game, 600);
    auto& hero = scene.add(game, 401);
    CHECK(!game.mayHaveComponent<CameraRig3D>());
    auto* rig = MUST(eye.addComponent(CameraRig3D{.target = 401}));
    CHECK(game.mayHaveComponent<CameraRig3D>());
    CHECK_ERROR(CameraRigSystem::update(game, scene, 0));
    MUST(eye.addComponent(Camera3D{.priority = 11}));
    hero.transform().position = {1, 0, 2};
    auto& pose = eye.transform();
    MUST(CameraRigSystem::update(game, scene, 0));
    CHECK(closeEnough(pose.position.x, 1) && closeEnough(pose.position.y, 3) && closeEnough(pose.position.z, 7));
    CHECK(looksAt(eye, {1, 1, 2}));

    rig->base.damping = .1f;
    hero.transform().position.x = 3;
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(pose.position.x, 2) && looksAt(eye, {3, 1, 2}));
    rig->base = {.mode = CameraShot3D::Orbit, .distance = 4, .yaw = 90, .pitch = 0, .blend = 0};
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(pose.position.x, 7) && closeEnough(pose.position.z, 2) && looksAt(eye, {3, 1, 2}));

    hero.setActive(false);
    rig->base.yaw = 0;
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(pose.position.x, 7));
    MUST(game.destroyObject(hero.id()));
    scene.items[1] = nullptr;
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(pose.position.x, 7));
    scene.items[1] = MUST(game.createObject("respawn"));
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(pose.position.x, 0) && closeEnough(pose.position.z, 4));

    auto& reverse = scene.add(game, 710);
    MUST(reverse.addComponent(CameraShot3D{.mode = CameraShot3D::Orbit, .distance = 4, .yaw = 180, .pitch = 0, .blend = 1}));
    rig->shot = 710;
    MUST(CameraRigSystem::update(game, scene, .5f));
    CHECK(closeEnough(std::abs(pose.position.x), 4) && closeEnough(pose.position.z, 0));
    CHECK(looksAt(eye, {0, 1, 0}));
    MUST(CameraRigSystem::update(game, scene, .5f));
    CHECK(closeEnough(pose.position.z, -4) && looksAt(eye, {0, 1, 0}));
    rig->target = 600;
    CHECK_ERROR(CameraRigSystem::update(game, scene, 0));
}

void switches(Runtime& game) {
    Scene scene;
    auto& eye = scene.add(game, 11);
    auto* lens = MUST(eye.addComponent(Camera3D{.priority = 10}));
    auto* rig = MUST(eye.addComponent(CameraRig3D{.target = 20}));
    rig->base.blend = 1;
    auto& actor = scene.add(game, 20);
    auto& a = scene.add(game, 31);
    a.transform().position = {8, 1, 2};
    MUST(a.addComponent(CameraShot3D{.mode = CameraShot3D::Fixed, .fov = 40, .blend = 1}));
    auto& b = scene.add(game, 32);
    b.transform().position = {-2, 2, 2};
    MUST(b.addComponent(Camera3D{.verticalFov = 80}));
    auto& zone = scene.add(game, 55);
    zone.transform().position.x = 2;
    zone.transform().rotation.y = 90;
    MUST(zone.addComponent(CameraZone3D{.shot = 31, .priority = 3, .half = {3, 1, .5f}}));
    auto& other = scene.add(game, 44);
    other.transform().position = {2, 0, 2};
    auto* second = MUST(other.addComponent(CameraZone3D{.shot = 32, .rig = 12, .priority = 3}));
    auto tick = [&](float dt) { MUST(CameraRigSystem::update(game, scene, dt)); };
    tick(0);
    CHECK(!rig->playback.active && closeEnough(lens->verticalFov, 60));
    actor.transform().position = {2, 0, 2};
    tick(.5f);
    CHECK(rig->playback.active == 31 && closeEnough(eye.transform().position.x, 4) && closeEnough(lens->verticalFov, 50));
    // Interrupt a blend. The next one starts at the actual displayed view.
    second->rig = 11;
    tick(0);
    CHECK(rig->playback.active == 32 && closeEnough(eye.transform().position.x, 4));
    tick(.5f);
    CHECK(closeEnough(eye.transform().position.x, 1) && closeEnough(lens->verticalFov, 65));
    tick(.5f);
    CHECK(closeEnough(eye.transform().position.x, -2) && closeEnough(lens->verticalFov, 80) && lens->priority == 10);
    second->priority = 2;
    tick(1);
    CHECK(rig->playback.active == 31 && closeEnough(lens->verticalFov, 40));
    rig->shot = 32;
    tick(1);
    CHECK(rig->playback.active == 32);
    rig->shot = 0;
    actor.transform().position.x = 4;
    tick(1);
    CHECK(!rig->playback.active && closeEnough(lens->verticalFov, 60) && closeEnough(eye.transform().position.x, 4));
    // A build without authored shots/zones still supports static camera cuts.
    constexpr CameraRigSystem::Features minimal{};
    rig->shot = 32;
    MUST(CameraRigSystem::update<minimal>(game, scene, 1));
    CHECK(rig->playback.active == 32 && closeEnough(lens->verticalFov, 80));
    rig->shot = 0;
    actor.transform().position.x = 2;
    MUST(CameraRigSystem::update<minimal>(game, scene, 1));
    CHECK(!rig->playback.active && closeEnough(lens->verticalFov, 60));
}

void collision(Runtime& game) {
    Scene scene;
    auto& hero = scene.add(game, 71);
    MUST(hero.addComponent(Physics::RigidBody3D{.fixed = true}));
    auto& eye = scene.add(game, 72);
    MUST(eye.addComponent(Camera3D{}));
    auto* rig = MUST(eye.addComponent(CameraRig3D{.target = 71}));
    rig->base = {.offset = {0, 0, 6}, .height = 0};
    auto& wall = scene.add(game, 73);
    wall.transform().position.z = 3;
    wall.transform().scale = {3, 3, 1};
    MUST(wall.addComponent(Physics::RigidBody3D{.fixed = true}));
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(eye.transform().position.z, 2.3f));
    rig->obstacles = 2;
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(eye.transform().position.z, 6));
    rig->obstacles = 1;
    wall.setActive(false);
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(eye.transform().position.z, 6));

    wall.setActive(true);
    wall.transform().rotation.x = 90;
    wall.transform().position.y = 1;
    wall.transform().scale = {3, .1f, 3};
    MUST(CameraRigSystem::update(game, scene, .1f));
    CHECK(closeEnough(eye.transform().position.z, 2.75f));
}

void failedSweep() {
    CameraRig3D::Playback state{};
    Camera3D lens;
    Transform pose{};
    const CameraShot3D shot{.mode = CameraShot3D::Follow, .fov = 45};
    const Vec3 point{1,2,3};
    const CameraMotion3D::Source source{shot, 7, nullptr, &point};
    auto blocked = [](Vec3, Vec3) -> Result<Vec3> { return fail("Collision query failed"); };
    CHECK_ERROR(CameraMotion3D::step(state, pose, lens, source, .1f, blocked));
    CHECK(!state.initialized && !state.active);
    CHECK(closeEnough(pose.position.z, 0) && closeEnough(lens.verticalFov, 60));
}

void rail(Runtime& game) {
    Scene scene;
    auto& eye = scene.add(game, 15);
    MUST(eye.addComponent(Camera3D{}));
    auto* rig = MUST(eye.addComponent(CameraRig3D{}));
    rig->base = {.mode = CameraShot3D::Rail, .spline = 9, .duration = 4, .loop = true};
    auto path = [](unsigned id) {
        static constexpr Vec3 points[]{{0, 1, 2}, {5, 1, 2}, {10, 1, 2}};
        return id == 9 ? Spline3D{points} : Spline3D{};
    };
    auto tick = [&](float dt) { return CameraRigSystem::update(game, scene, dt, path); };
    CHECK_ERROR(CameraRigSystem::update(game, scene, 1));
    CHECK(!rig->playback.initialized);
    MUST(tick(2));
    CHECK(closeEnough(eye.transform().position.x, 5) && looksAt(eye, {9, 1, 2}));
    MUST(tick(3));
    CHECK(closeEnough(eye.transform().position.x, 2.5f));
    rig->base.loop = false;
    MUST(tick(5));
    CHECK(closeEnough(eye.transform().position.x, 10));
    MUST(tick(2));
    CHECK(closeEnough(eye.transform().position.x, 10));
    rig->base.duration = 0;
    rig->base.t = 1;
    MUST(tick(.1f));
    CHECK(closeEnough(eye.transform().position.x, 10));
    rig->base.spline = 3;
    CHECK_ERROR(tick(0));
    CHECK(closeEnough(eye.transform().position.x, 10) && rig->playback.path == 9);
    CHECK_ERROR(tick(-1));
    rig->base.fov = std::numeric_limits<float>::quiet_NaN();
    CHECK(!rig->valid());
}
}

int main(int, char** argv) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, argv[0]));
    follow(game);
    collision(game);
    failedSweep();
    switches(game);
    rail(game);
}
