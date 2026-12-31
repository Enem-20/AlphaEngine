#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
#include <Alpha/Engine/CharacterMotorSystem.hpp>
#include <Alpha/Engine/SceneWorld.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::AI;
using namespace Alpha::Engine::Physics;
namespace {
using System = NpcSystem<4, 4, 16, 4>;
void decisions() {
    Npc npc;
    Patrol patrol;
    PatrolDecision::Destination goal{};
    auto choose = [&] { return PatrolDecision::chooseDestination(npc, &patrol, .5f, goal); };
    CHECK(!choose() && npc.mode == Npc::Mode::Idle);
    patrol.count = 1;
    patrol.waiting = .5f;
    patrol.points[0].x = 2;
    CHECK(!choose() && npc.mode == Npc::Mode::Waiting);
    CHECK(choose() && npc.mode == Npc::Mode::Patrol && goal.goal.x == 2);
    npc.focus.sense = Observation::Sound;
    npc.focus.position.x = 3;
    CHECK(choose() && npc.mode == Npc::Mode::Investigate && goal.goal.x == 3);
    npc.focus.sense = Observation::Sight;
    CHECK(choose() && npc.mode == Npc::Mode::Pursuit && goal.speed == npc.chaseSpeed);
}
void facing() {
    auto rotate = [](float radians) {
        const auto value = FixedMath::rotation(radians);
        CHECK(std::bit_cast<unsigned>(value.sine) == std::bit_cast<unsigned>(float(std::sin(double(radians)))));
        CHECK(std::bit_cast<unsigned>(value.cosine) == std::bit_cast<unsigned>(float(std::cos(double(radians)))));
    };
    for (float special : {-0.f, 0.f, .00001f, 0x1p-12f, 1.5707964f, -1.5707964f, 3.1415927f, -3.1415927f, 4.f, -18.f})
        rotate(special);
    for (int i = -32768; i <= 32768; ++i) rotate(i * (1.f/8192));
    // Exercise every quadrant, signed zeros, equal components and vectors
    // close to an axis. The console ultimately rounds libm's double to float.
    auto check = [](float a, float b) {
        const float reference = float(std::atan2(double(a), double(b)));
        CHECK(std::bit_cast<unsigned>(FixedMath::heading(a, b)) == std::bit_cast<unsigned>(reference));
    };
    for (float zero : {0.f, -0.f}) {
        check(zero, 0.f);
        check(zero, -0.f);
    }
    for (int i = -32; i <= 32; ++i) {
        for (float y : {-1.f, -0.f, 0.f, 1.f}) {
            const float x = std::ldexp(y < 0 ? -1.f : 1.f, i);
            check(y, x);
            check(y, -x);
            check(x, y);
            check(-x, y);
        }
    }
    // Include table knots, halfway points and their adjacent floats.
    for (int i = 0; i <= 64; ++i) {
        const float r = i / 64.f;
        for (float edge : {std::nextafter(r, -1.f), r, std::nextafter(r, 2.f)})
            for (float x : {-1.f, 1.f}) {
                check(edge, x);
                check(-edge, x);
                check(x, edge);
                check(x, -edge);
            }
    }
    unsigned state = 0x126578u;
    auto sample = [&] {
        state = state * 1664525u + 1013904223u;
        return std::bit_cast<float>((state & 0x807fffffu) | 0x3f800000u);
    };
    for (unsigned i = 0; i < 65536; ++i) {
        const auto x = sample();
        check(std::ldexp(sample(), int(i % 17) - 8), x);
    }
}
void neighbourhood() {
    // Exercise both the small fixed index and the larger sorted index with
    // ties, negative coordinates and an incoming actor outside sight range.
    auto check = []<unsigned N>() {
        NpcCrowd<N, N> crowd;
        const Agent self{1, {-2, 0, -0.f}};
        crowd.agents[0] = self;
        crowd.agents[1] = {2, {-2, 0, -9}, {0, 0, 8}};
        crowd.agents[2] = {3, {-2, 5, 0}};
        for (unsigned i = 3; i < N; ++i) crowd.agents[i] = {i + 1, {float(20 + i), 0, 0}};
        crowd.stimuli[0] = {6, {-2, 0, 1}};
        crowd.stimuli[1] = {5, {-3, 0, 0}};
        crowd.stimuli[2] = {8, {2, 0, 0}, 5};
        crowd.stimuli[3] = {9, {-3, 0, 0}, 5, 2};
        for (unsigned i = 4; i < N; ++i) crowd.stimuli[i] = {i + 10, {-2, 0, float(20 + i)}};
        crowd.prepare(N, N);
        const Queries3D empty({});
        const auto nearby = crowd.neighbours(self, 2, 1);
        CHECK(nearby.size() == 2);
        const Avoidance avoid{1, 0};
        const auto actual = avoid.steerLocal(empty, self, {0, 0, -2}, nearby);
        const auto all = avoid.steer(empty, self, {0, 0, -2}, crowd.agents);
        CHECK(actual.velocity.x == all.velocity.x && actual.velocity.z == all.velocity.z &&
              actual.safeTime == all.safeTime && actual.velocity.z != -2);
        const Perception senses{.sight = 2, .minDot = -1, .hearing = 10, .targets = 1};
        for (bool deferred : {true, false}) {
            auto sources = crowd.sources(self, senses, deferred);
            CHECK(sources.size() == 3);
            const auto seen = senses.updateLocal(empty, self.id, self.position, {0, 0, -1}, sources);
            CHECK(seen.id == 5 && seen.sense == Observation::Sight);
        }
        NeighbourRange range;
        CHECK(crowd.neighbours(self, 2, 1, range).size() == 2);
        CHECK(crowd.neighbours(self, 2, .5f, range).size() == 1);
        CHECK(crowd.neighbours(self, 2, 1, range).size() == 2);
        crowd.agents[1].velocity = {};
        crowd.prepare(N, N);
        CHECK(crowd.neighbours(self, 2, 1, range).size() == 1);
        CHECK(crowd.neighbours(self, 10, 1, range).size() == 2);
        crowd.prepare(1, 0);
        CHECK(crowd.neighbours(self, 2, 1).empty() && crowd.sources(self, senses, false).empty());
    };
    check.template operator()<6>();
    check.template operator()<24>();
}

void sharedRoutes(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    NavTriangle tiles[]{{{{0,0,0},{10,0,0},{0,0,10}}}, {{{10,0,0},{10,0,10},{0,0,10}}}};
    CHECK(connectNavMesh(tiles));
    NavMesh mesh(tiles);
    GameObject* guards[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        auto* guard = guards[i] = MUST(game.createObject("Guard"));
        guard->transform().position = {1, 0, 1 + i * 2.f};
        MUST(guard->addComponent<Npc>());
        auto* route = MUST(guard->addComponent<Patrol>());
        route->count = 1;
        route->points[0] = {9, 0, 8};
    }
    System system;
    system.plansPerStep = 1;
    MUST(system.step(game, mesh, .1f));
    CHECK(system.plans() == 1 && system.reusedRoutes() == 3);
    for (auto* guard : guards) CHECK(guard->transform().position.x > 1);

    // A new first leg can be blocked even when the original path was clear.
    auto* last = guards[3];
    last->setActive(false);
    MUST(system.step(game, mesh, .1f));
    last->setActive(true);
    Collider3D wall[]{Collider3D::box({3,1,6}, {.1f,1,.1f}, 42)};
    system.plansPerStep = 0;
    MUST(system.step(game, mesh, .1f, Queries3D(wall)));
    CHECK(!system.reusedRoutes() && last->getComponent<Npc>()->mode == Npc::Mode::Planning);
    MUST(system.step(game, mesh, .1f));
    CHECK(!system.plans() && system.reusedRoutes() == 1);

    system.invalidate();
    MUST(system.step(game, mesh, .1f));
    CHECK(!system.plans() && !system.reusedRoutes());
    for (auto* guard : guards) CHECK(guard->getComponent<Npc>()->mode == Npc::Mode::Planning);

    // Moving destinations exhaust the budget every step. The next batch
    // starts at the first waiter even if earlier actors request new plans.
    system.plansPerStep = 2;
    unsigned served[4]{};
    for (unsigned tick = 0; tick < 4; ++tick) {
        for (unsigned i = 0; i < 4; ++i)
            guards[i]->getComponent<Patrol>()->points[0] = {8 + .3f * tick, 0, 4 + float(i)};
        MUST(system.step(game, mesh, .1f));
        CHECK(system.plans() == 2 && !system.reusedRoutes());
        for (unsigned i = 0; i < 4; ++i)
            served[i] += guards[i]->getComponent<Npc>()->mode == Npc::Mode::Patrol;
    }
    for (unsigned turns : served) CHECK(turns == 2);

    // Limiting decisions also schedules uncached paths fairly. Positions
    // still update for every actor whose route is already available.
    system.invalidate();
    system.plansPerStep = 4;
    system.decisionsPerStep = 1;
    for (unsigned tick = 0; tick < 4; ++tick) {
        MUST(system.step(game, mesh, .001f));
        CHECK(system.plans() == 1 && system.queuedPlans() == 3 - tick);
        CHECK(system.reducedDecisions() == tick);
    }
    system.decisionsPerStep = 4;

    // The door now owns the previously shared edge. Neither previous
    // private paths nor the shared prefix may bypass its new state.
    NavOverlay overlay;
    NavConnection door[1];
    CHECK(overlay.bind(tiles, {}, door));
    NavMesh gated(overlay);
    for (auto* guard : guards) guard->getComponent<Patrol>()->points[0] = {9, 0, 8};
    MUST(system.step(game, gated, .1f));
    CHECK(system.plans() == 1 && system.reusedRoutes() == 3);
    CHECK(overlay.setLink(0, NavLink{.from = {4,0,4}, .to = {6,0,6}, .enabled = false}));
    system.plansPerStep = 4;
    MUST(system.step(game, gated, .1f));
    CHECK(system.plans() == 4 && !system.reusedRoutes());
    for (auto* guard : guards) CHECK(guard->getComponent<Npc>()->mode == Npc::Mode::Blocked);
}

void controls(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    struct Level {} level;
    System npcs;
    MUST(npcs.update(game, level, .1f));
    CHECK(!npcs.active());
    auto* actor = MUST(game.createObject("Guard"));
    const auto id = actor->id();
    auto* npc = MUST(actor->addComponent<Npc>());
    auto* route = MUST(actor->addComponent<Patrol>());
    route->points[0] = {1,0,0};
    route->points[1] = {1,0,-1};
    route->count = 2;
    route->pause = .25f;
    route->pingPong = true;
    npc->speed = 1;
    for (unsigned i = 0; i < 5; ++i) MUST(npcs.update(game, level, .25f));
    CHECK(route->next == 1 && npc->mode == Npc::Mode::Waiting && actor->transform().position.x == 1);
    auto* player = MUST(game.createObject("Player"));
    auto* target = MUST(player->addComponent<NpcTarget>());
    player->transform().position = {4,0,0};
    MUST(npcs.update(game, level, .1f));
    CHECK(npc->mode == Npc::Mode::Pursuit && npc->focus.id == player->id());
    player->setActive(false);
    MUST(npcs.update(game, level, .1f));
    CHECK(npc->mode == Npc::Mode::Investigate && npc->focus.sense == Observation::Memory);
    player->setActive(true);
    target->layer = 2;
    npc->perception.targets = 1;
    npc->perception.remember = .15f;
    MUST(npcs.update(game, level, .1f));
    CHECK(!npc->focus && npc->mode == Npc::Mode::Waiting);
    const auto saved = MUST(game.serializeGame());
    route->next = 0;
    MUST(game.deserializeGame(saved));
    actor = game.findObject(id);
    route = actor->getComponent<Patrol>();
    CHECK(route && route->next == 1 && route->waiting > 0);
    actor->setActive(false);
    MUST(npcs.update(game, level, .1f));
    CHECK(!npcs.active());
    actor->setActive(true);
    MUST(npcs.update(game, level, .1f));
    CHECK(npcs.active() == 1);
    route->count = 5;
    CHECK_ERROR(npcs.update(game, level, .1f));
    route->count = 2;
    CHECK_ERROR(npcs.update(game, level, -.1f));
    for (unsigned i = 0; i < 30; ++i) {
        MUST(npcs.update(game, level, .1f));
        if (!route->next) break;
    }
    CHECK(!route->next && route->reverse);
}
void sceneQueries(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    NavTriangle tiles[]{{{{0,0,0},{4,0,0},{0,0,4}}}, {{{4,0,0},{4,0,4},{0,0,4}}}};
    CHECK(connectNavMesh(tiles));
    struct Level {
        struct Obstacles {
            unsigned reads{};
            Queries3D queries3D() {
                ++reads;
                return Queries3D({});
            }
        } physics;
        NavMesh mesh;
        const NavMesh& navigation() const { return mesh; }
    } level{{}, NavMesh(tiles)};
    System npcs;
    MUST(npcs.update(game, level, .1f));
    CHECK(!level.physics.reads);
    auto* guard = MUST(game.createObject("Guard"));
    guard->transform().position = {.5f, 0, .5f};
    auto* npc = MUST(guard->addComponent<Npc>());
    npc->perception.minDot = -1;
    auto* player = MUST(game.createObject("Player"));
    MUST(player->addComponent<NpcTarget>());
    player->transform().position = {3.5f,0,3.5f};
    for (unsigned i = 0; i < 25; ++i) MUST(npcs.update(game, level, .1f));
    auto distance = query::length(query::sub(player->transform().position, guard->transform().position));
    CHECK(level.physics.reads == 25 && npc->mode == Npc::Mode::Pursuit);
    CHECK(std::abs(distance - npc->stopDistance) < .001f);
    player->transform().position.x = .2f;
    MUST(npcs.update(game, level, .1f));
    CHECK(npc->velocity.x < 0 && npcs.plans() == 1);
}

void motorControl(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    struct Level { struct Physics { int solid{}; } physics; } scene;
    System npcs;
    CharacterMotorSystem<4, 4> motors;
    auto* guard = MUST(game.createObject("Guard"));
    auto* npc = MUST(guard->addComponent(Npc{.speed = 2}));
    auto* motor = MUST(guard->addComponent<CharacterMotor>());
    auto* route = MUST(guard->addComponent<Patrol>());
    route->points[0] = {2, 0, 0};
    route->count = 1;
    route->pause = .3f;
    auto* floor = MUST(game.createObject("Floor"));
    floor->transform() = {{0, -.5f, 0}, {}, {12, 1, 8}};
    MUST(floor->addComponent(RigidBody3D{.fixed = true}));
    auto* step = MUST(game.createObject("Step"));
    step->transform() = {{2, .1f, 0}, {}, {2, .2f, 4}};
    MUST(step->addComponent(RigidBody3D{.fixed = true}));
    constexpr float dt = 1.f / 60;
    FrameProfiler samples;
    samples.record(true);
    {
        auto scope = samples.frame(game);
        MUST(npcs.update(game, scene, dt));
    }
    CHECK(samples.latest().count == 3 && std::string_view(samples.latest().entries[0].phase) == "AI");
    CHECK(guard->transform().position.x == 0 && motor->desiredVelocity.x == 2 && !npc->velocity.x);
    unsigned routes{};
    npcs.visitRoutes([&](auto id, std::span<const Vec3> path) {
        CHECK(id == guard->id() && path.size() == 1 && path[0].x == 2);
        ++routes;
    });
    CHECK(routes == 1);
    motor->addRootMotion({.01f, 0, 0});
    {
        auto scope = samples.frame(game);
        MUST(motors.update(game, scene, dt));
    }
    CHECK(samples.latest().count == 3 && std::string_view(samples.latest().entries[1].name) == "Collision bounds");
    CHECK(std::abs(npc->velocity.x - .6f) < .001f && motor->velocity.x == npc->velocity.x);
    bool stepped{};
    for (unsigned i = 0; i < 95 && npc->mode != Npc::Mode::Waiting; ++i) {
        MUST(npcs.update(game, scene, dt));
        MUST(motors.update(game, scene, dt));
        stepped |= motor->stepped;
    }
    CHECK(stepped && motor->ground == step->id() && guard->transform().position.x > 1.99f);
    CHECK(npc->mode == Npc::Mode::Waiting && !motor->desiredVelocity.x && !npc->velocity.x);
    npcs.visitRoutes([](auto, auto) { CHECK(false); });
    motor->jumpRequested = true;
    MUST(npcs.update(game, scene, dt));
    MUST(motors.update(game, scene, dt));
    CHECK(!motor->grounded && npc->velocity.y > 0);
}

void meshQueries(char* executable) {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    auto* guard = MUST(game.createObject("Guard"));
    guard->transform().position = {.2f, 0, .2f};
    auto* npc = MUST(guard->addComponent<Npc>());
    auto* route = MUST(guard->addComponent<Patrol>());
    route->count = 1;
    route->points[0] = {1.7f,0,1.7f};
    NavTriangle tiles[]{{{{0,0,0},{2,0,0},{0,0,2}}}, {{{2,0,0},{2,0,2},{0,0,2}}}};
    CHECK(connectNavMesh(tiles));
    NavMesh mesh(tiles);
    System system;
    Collider3D solids[]{Collider3D::box({1,1,1}, {.3f,1,.3f}, 42)};
    MUST(system.step(game, mesh, .1f, Queries3D(solids)));
    CHECK(npc->mode == Npc::Mode::Blocked && guard->transform().position.x == .2f);
    for (unsigned i = 0; i < 25; ++i) MUST(system.step(game, mesh, .1f));
    CHECK(guard->transform().position.x > 1.69f && guard->transform().position.z > 1.69f);
    route->points[0] = {4,0,4};
    MUST(system.step(game, mesh, .1f));
    CHECK(npc->mode == Npc::Mode::Blocked);
    auto* second = MUST(game.createObject("Other"));
    second->transform().position = {.1f,0,.1f};
    MUST(second->addComponent<Npc>());
    route->points[0] = {1,0,1};
    MUST(second->addComponent(*route));
    system.plansPerStep = 1;
    for (unsigned i = 0; i < 4; ++i) {
        MUST(system.step(game, mesh, .1f));
        CHECK(system.plans() <= 1);
    }
    CHECK(second->transform().position.x > .1f && guard->transform().position.x < 1.7f);
    unsigned routes{};
    system.visitRoutes([&](auto id, std::span<const Vec3> path) {
        CHECK((id == guard->id() || id == second->id()) && !path.empty());
        ++routes;
    });
    CHECK(routes == 2);
    system.invalidate();
    system.visitRoutes([](auto, auto) { CHECK(false); });
    NpcSystem<1, 1, 8> tiny;
    CHECK_ERROR(tiny.step(game, mesh, .1f));
}
// Up to three rows of four walkable tiles. The guard starts in tile a.
struct Reader {
    Status index(Runtime&, auto tiles, auto* files) {
        for (unsigned i = 0; i < tiles.size(); ++i) files[i].bytes = i ? 44 : 48;
        return {};
    }
    Status begin(Runtime&, const char* path, const auto&, unsigned char* out) {
        const unsigned region = path[0] - 'a';
        auto write = [&](unsigned v) {
            for (unsigned shift = 0; shift < 32; shift += 8) *out++ = static_cast<unsigned char>(v >> shift);
        };
        for (auto word : {WorldChunk::magic, region % 4, region / 4, 1u, std::bit_cast<unsigned>(2.f),
                          0u, unsigned(!region), 1u, region})
            write(word);
        if (!region) write(101);
        write(0);
        write(0);
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*) { return true; }
    void finish() {}
};
struct Scene {
    using Id = decltype(std::declval<GameObject&>().id());
    Id ids[3]{};
    unsigned count{2};
    static constexpr unsigned sources[]{101, 202};
    struct Level {
        const char* name;
        const unsigned* sourceIds;
        unsigned count;
    };
    Level currentLevel() const { return {"World", sources, 2}; }
    unsigned revision() const { return 1; }
    unsigned objectCount() const { return count; }
    Result<GameObject*> spawn(Runtime& game, const char* name) {
        auto* object = MUST(game.createObject(name));
        count = 3;
        ids[2] = object->id();
        return object;
    }
    int camera(Runtime&) { return -1; }
    GameObject* object(Runtime& game, unsigned i) { return game.findObject(ids[i]); }
    Status spawnWorld(Runtime& game, unsigned slot, bool defaults) {
        auto* object = MUST(game.createPersistentObject("Guard"));
        ids[slot] = object->id();
        if (!defaults) return {};
        object->transform().position = {.5f, 0, .5f};
        MUST(object->addComponent(Npc{.speed = 2, .travel = true}));
        auto* patrol = MUST(object->addComponent<Patrol>());
        patrol->points[0] = {3.5f, 0, .5f};
        patrol->points[1] = {.5f, 0, .5f};
        patrol->count = 2;
        patrol->pause = 2;
        return {};
    }
    void restoredWorld(Runtime&, unsigned) {}
    Status releaseWorld(Runtime& game, unsigned i) {
        if (ids[i]) MUST(game.destroyObject(ids[i]));
        ids[i] = {};
        return {};
    }
    bool reserveWorldHandles(unsigned n) { return n == 2; }
    void bindWorldHandles(Runtime&, std::span<const Id> saved) {
        ids[0] = saved[0];
        ids[1] = saved[1];
    }
    SceneWorld<Runtime, Scene, 9, Reader, false, true, 3> world;
};

void slidingWindow(char* executable) {
    const char* paths[]{"a","b","c","d","e","f","g","h","i","j","k","l"};
    WorldRegion tiles[12];
    unsigned offsets[13]{};
    for (unsigned i = 0; i < 12; ++i) {
        tiles[i] = {paths[i], {1.f + 2 * (i % 4), 0, 1.f + 2 * (i / 4)}, 3.f, 3.5f};
        offsets[i+1] = 1;
    }
    constexpr unsigned members[]{101};
    const WorldDefinition map{"World", tiles, members, offsets, {}, 202, 512, false};
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    Scene scene;
    scene.ids[1] = MUST(game.createPersistentObject("Observer"))->id();
    auto look = [&](float x, unsigned resident) {
        scene.object(game, 1)->transform().position = {x, 0, 3};
        for (unsigned tick = 0; tick < 20; ++tick) {
            MUST(scene.world.update(game, scene, {&map, 1}));
            auto stats = scene.world.usage();
            CHECK(stats.peak <= 512 && stats.transitions <= 2);
            if (stats.pending) continue;
            CHECK(stats.resident == resident && MUST(scene.world.navigation()) == 2 * resident);
            return;
        }
        CHECK(false);
    };
    look(3, 9);
    NpcSystem<4, 4, 24, 4> npcs;
    auto* actor = scene.object(game, 0);
    CHECK(actor);
    auto walk = [&](float goal) {
        auto* patrol = actor->getComponent<Patrol>();
        patrol->points[0].x = goal;
        patrol->next = 0;
        patrol->waiting = 0;
        for (unsigned i = 0; i < 60 && !patrol->next; ++i) MUST(npcs.update(game, scene, .1f));
        CHECK(patrol->next == 1 && actor->transform().position.x > goal - .01f);
    };
    walk(5.5f);
    look(5, 9); // drop the spawn tile and stitch a new column into the navigation mesh
    CHECK(scene.world.find(101) == actor && scene.world.regionUsage(2).objects == 1);
    walk(7.5f);
    look(40, 0);
    CHECK(!scene.world.find(101));
    auto save = MUST(game.serializeGame());
    MUST(game.deserializeGame(save));
    look(5, 9);
    auto* restored = scene.world.find(101);
    CHECK(restored && restored->transform().position.x > 7.49f);
    CHECK(restored->getComponent<Patrol>()->next == 1 && scene.world.regionUsage(3).objects == 1);
}

void regions(char* executable) {
    constexpr WorldRegion tiles[]{{"a", {1,0,1}, 1.25f, 1.5f}, {"b", {3,0,1}, 1.25f, 1.5f}};
    constexpr unsigned members[]{101}, offsets[]{0,1,1};
    const WorldDefinition map{"World", tiles, members, offsets, {}, 202, 512, false};
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, executable));
    Scene scene;
    scene.ids[1] = MUST(game.createPersistentObject("Observer"))->id();
    auto look = [&](float x) {
        scene.object(game, 1)->transform().position = {x, 0, 1};
        for (unsigned i = 0; i < 8; ++i) {
            MUST(scene.world.update(game, scene, {&map, 1}));
            if (!scene.world.usage().pending) return;
        }
        CHECK(false);
    };
    System npcs;
    look(1);
    MUST(npcs.update(game, scene, .1f));
    CHECK(scene.world.tracked(101));
    auto* actor = scene.world.find(101);
    CHECK(actor && actor->getComponent<Npc>()->mode == Npc::Mode::Blocked);
    const auto original = actor->id();
    look(2);
    CHECK(scene.world.usage().resident == 2);
    for (unsigned i = 0; i < 50; ++i) {
        MUST(npcs.update(game, scene, .1f));
        if (actor->getComponent<Patrol>()->next) break;
    }
    CHECK(actor->transform().position.x > 3.49f);
    look(3);
    CHECK(scene.world.find(101) == actor && scene.world.regionUsage(1).objects == 1);
    look(1);
    CHECK(!game.findObject(original) && !scene.world.find(101));
    MUST(npcs.update(game, scene, .1f));
    CHECK(!npcs.active());
    auto save = MUST(game.serializeGame());
    MUST(game.deserializeGame(save));
    look(3);
    actor = scene.world.find(101);
    CHECK(actor && actor->transform().position.x > 3.49f);
    CHECK(actor->getComponent<Patrol>()->next == 1 && actor->getComponent<Patrol>()->waiting == 2);
    MUST(npcs.update(game, scene, .1f));
    CHECK(actor->getComponent<Npc>()->mode == Npc::Mode::Waiting);

    auto* spawned = MUST(scene.spawn(game, "Companion"));
    spawned->transform().position = {3, 0, 1};
    auto* dynamic = MUST(spawned->addComponent(Npc{.travel = true, .travellerKey = 101}));
    CHECK_ERROR(npcs.update(game, scene, .1f));
    dynamic->travellerKey = 900;
    MUST(npcs.update(game, scene, .1f));
    CHECK(scene.world.find(900) == spawned && scene.world.find(101) == actor);
    look(1);
    CHECK(!scene.world.find(900));
    look(3);
    auto* returned = scene.world.find(900);
    CHECK(returned && returned->getComponent<Npc>()->travellerKey == 900);
}
}
int main(int, char** argv) {
    decisions();
    facing();
    neighbourhood();
    sharedRoutes(argv[0]);
    controls(argv[0]);
    sceneQueries(argv[0]);
    motorControl(argv[0]);
    meshQueries(argv[0]);
    regions(argv[0]);
    slidingWindow(argv[0]);
}
