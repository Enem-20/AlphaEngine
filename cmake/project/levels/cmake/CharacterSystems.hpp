#pragma once

// GameSystems.hpp supplies the rig catalogue and the game's own systems.
// Keep phase ordering and the lifetime of scene resources in the C++ schedule.
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
#include <Scenes.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
#endif
#if ALPHA_SCENE_CHARACTER_MOTOR || (ALPHA_EDITOR && ALPHA_PHYSICS_3D)
#include <Scenes.hpp>
#include <Alpha/Engine/CharacterMotorSystem.hpp>
#define ALPHA_CHARACTER_MOVEMENT 1
#endif
#if ALPHA_SCENE_CHARACTER_RIGS
#include <Scenes.hpp>
#include <Alpha/Engine/AnimationActor.hpp>
#endif

namespace Gameplay {
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
struct NpcSimulationSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Simulation;
    using Resource = Alpha::Engine::AI::NpcSystem<>;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt, Resource& agents) {
        return agents.update(runtime, scenes, dt);
    }
};
template<class Base> using WithAgents = typename Base::template Prepend<NpcSimulationSystem>;
#define ALPHA_CHARACTER_AGENT_COUNT 1
#else
template<class Base> using WithAgents = Base;
#define ALPHA_CHARACTER_AGENT_COUNT 0
#endif

#if ALPHA_SCENE_CHARACTER_RIGS
struct CharacterAnimationSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Animation;
#if ALPHA_CHARACTER_MOVEMENT
    static constexpr int order = -2;
#endif
    using Resource = Alpha::Engine::Animation::Actors<Scenes>;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt, Resource& actors) {
#if ALPHA_CHARACTER_MOVEMENT
        return actors.prepare(runtime, scenes, dt, characterRigs);
#else
        return actors.update(runtime, scenes, dt, characterRigs);
#endif
    }
};
#endif

#if ALPHA_CHARACTER_MOVEMENT
struct CharacterMovementSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Animation;
    static constexpr int order = -1;
    Alpha::Engine::Physics::CharacterMotorSystem<> motors;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt) {
        return motors.update(runtime, scenes, dt);
    }
};

#if ALPHA_SCENE_CHARACTER_RIGS
struct CharacterPoseSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Animation;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt,
                                 CharacterAnimationSystem::Resource& actors) {
        return actors.finish(runtime, scenes, dt);
    }
};
template<class Base>
using WithCharacters = typename WithAgents<Base>::template Prepend<CharacterMovementSystem, CharacterPoseSystem>;
#define ALPHA_CHARACTER_SYSTEM_COUNT (ALPHA_CHARACTER_AGENT_COUNT + 2)
#else
template<class Base>
using WithCharacters = typename WithAgents<Base>::template Prepend<CharacterMovementSystem>;
#define ALPHA_CHARACTER_SYSTEM_COUNT (ALPHA_CHARACTER_AGENT_COUNT + 1)
#endif
#else
template<class Base> using WithCharacters = WithAgents<Base>;
#define ALPHA_CHARACTER_SYSTEM_COUNT ALPHA_CHARACTER_AGENT_COUNT
#endif
}
