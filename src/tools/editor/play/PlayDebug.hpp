#pragma once
#include <Alpha/Engine/Authoring/EcsDebug.hpp>

namespace Editor {
template<class Adapter>
struct PlayDebug {
    using Debug = Alpha::Engine::Authoring::EcsDebug;

    static void systems(void* data, std::vector<Debug::System>& out) {
        if (data) Debug::systems(Adapter::debugGame(data), out);
        else out.clear();
    }
    static bool enableSystem(void* data, unsigned index, bool enabled) {
        return data && Debug::enableSystem(Adapter::debugGame(data), index, enabled);
    }
};
}
