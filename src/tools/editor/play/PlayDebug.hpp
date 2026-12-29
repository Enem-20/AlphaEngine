#pragma once
#include <Alpha/Engine/Authoring/EcsDebug.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
#include "PlayApi.hpp"

namespace Editor {
template<class Adapter>
struct PlayDebug {
    using Debug = Alpha::Engine::Authoring::EcsDebug;
    static void routes(void* data, const PlayApi::Route& visit) {
        if (data) Debug::visitResource<Alpha::Engine::AI::NpcSystem<>>(Adapter::debugGame(data),
            [&](const auto& agents) { agents.visitRoutes(visit); });
    }

    static void systems(void* data, std::vector<Debug::System>& out) {
        if (data) Debug::systems(Adapter::debugGame(data), out);
        else out.clear();
    }
    static bool enableSystem(void* data, unsigned index, bool enabled) {
        return data && Debug::enableSystem(Adapter::debugGame(data), index, enabled);
    }
};
}
