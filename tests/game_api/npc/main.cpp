#include "../../Check.hpp"
#include <Scenes.hpp>
#include <GameSystems.hpp>
#include <Alpha/Engine/NpcSystem.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::AI;

int main(int, char** argv) {
    auto game = MUST(Runtime::create({.workers=1, .silent=true, .headless=true}, argv[0]));
    Gameplay::Scenes scenes;
    MUST(scenes.start(game));
    auto* guard = scenes.object(game, 0);
    auto* player = scenes.object(game, 1);
    auto* wall = scenes.object(game, 2);
    auto* npc = guard->getComponent<Npc>();
    auto* route = guard->getComponent<Patrol>();
    auto* target = player->getComponent<NpcTarget>();
    CHECK(npc && npc->speed == 2 && npc->perception.targets == 2);
    CHECK(route && route->count == 2 && route->pingPong && route->points[1].x == -2);
    CHECK(target && target->layer == 2 && wall->getComponent<Physics::RigidBody3D>());
    auto* policy = guard->getComponent<AdaptiveUpdate>();
    CHECK(policy && policy->hiddenInterval == 5 && policy->farDistance == 25);
    auto* link = wall->getComponent<Physics::NavLink>();
    CHECK(link && !link->enabled && link->kind == Physics::NavLink::Ladder && link->to.y == 3);
    auto* obstacle = wall->getComponent<Physics::NavObstacle>();
    CHECK(obstacle && obstacle->radius == .25f);
    guard->transform().position = {};
    player->transform().position = {0,0,-4};
    wall->transform().position = {0,1,-2};
    wall->transform().scale = {3,2,.2f};

    NpcSystem<> system;
    static_assert(sizeof(system) < 200);
    auto tick = [&] { MUST(system.update(game, scenes, .1f)); };
    tick();
    CHECK(npc->mode == Npc::Mode::Patrol && guard->transform().position.x > .19f);
    target->noise = 6;
    tick();
    CHECK(npc->mode == Npc::Mode::Investigate && npc->focus.sense == Observation::Sound);
    wall->setActive(false);
    target->noise = 0;
    tick();
    CHECK(npc->mode == Npc::Mode::Pursuit && guard->transform().position.z < 0);
    player->setActive(false);
    for (unsigned i = 0; i < 24; ++i) tick();
    CHECK(npc->mode == Npc::Mode::Patrol && !npc->focus);

    // Exercise the real generated order with an imported rig. The root moves
    // twice as fast as the motor request and must be applied exactly once.
    player->setActive(true);
    auto* motor = player->getComponent<Physics::CharacterMotor>();
    CHECK(motor && motor->gravity == 0 && motor->speed == 1 && player->getComponent<Animation::MotionLink>());
    motor->drive(1, 0);
    Gameplay::GameSystems::Pipeline pipeline;
    MUST(pipeline.sync(game, scenes));
    MUST(pipeline.update(game, scenes, .1f, GameInput{}));
    CHECK(policy->frame && policy->due);
    CHECK(motor->initialized && !motor->hasRootMotion);
    CHECK(std::abs(player->transform().position.x - .2f * player->transform().scale.x) < .001f);
}
