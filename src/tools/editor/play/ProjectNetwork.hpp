#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/Datagram.hpp>
#include <Alpha/Engine/NetworkComponents.hpp>
#include <span>
#include <string_view>

namespace Alpha::Engine::Net {
class SceneCredentials;
}

namespace Editor {
// Optional Play module export. Instance callbacks use the pointer returned
// by this module's PlayApi::create. The game's frame owns the network update.
struct ProjectNetwork {
    using Members = std::span<const unsigned> (*)(const char* scene);
    static constexpr unsigned revision = 1;
    unsigned version{};

    // Configure before start. Scene changes and save restoration reuse the
    // borrowed credentials, so their owner must keep them until PlayApi::destroy.
    Alpha::Engine::Status (*configure)(void*, const Alpha::Engine::NetworkSession&,
                                       const Alpha::Engine::Net::SceneCredentials*){};
    Alpha::Engine::Result<Alpha::Engine::Net::Endpoint> (*local)(void*){};
    Alpha::Engine::Status (*input)(void*, Alpha::Engine::Vec3){};
    Alpha::Engine::Status (*devices)(void*, std::string_view mode, unsigned player, bool automatic){};
    Members worldMembers{};

    constexpr bool compatible() const {
        return version == revision && configure && local && input && devices && worldMembers;
    }
};
using ProjectNetworkEntry = const ProjectNetwork* (*)();
}
