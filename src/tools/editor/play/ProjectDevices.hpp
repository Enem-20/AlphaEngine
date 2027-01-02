#pragma once

#include "ProjectNetwork.hpp"
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/PlayerPorts.hpp>
#include <concepts>
#include <memory>

namespace Editor {
// Automatic sessions run their regular movement systems. Deliver remote
// directions only on the server, never during client prediction or replay.
inline Alpha::Engine::Status routePlayerInput(Alpha::Engine::GameObject& object, Alpha::Engine::Vec3 axes,
                                               float, float dt) {
    using namespace Alpha::Engine;
    auto* routing = PlayerRouting::current();
    if (!routing || !routing->automatic()) return fail("Missing automatic player input routing");
    if (routing->client()) return {};
    const auto* owner = object.getComponent<NetworkPrediction>();
    if (!owner) return fail("Missing player input owner");
    routing->receive(owner->player, axes, dt);
    return {};
}

template<class Adapter>
consteval ProjectNetwork projectNetworkBinding(ProjectNetwork::Members members) {
    using namespace Alpha::Engine;
    using Address = Result<Net::Endpoint>;
    if constexpr (requires(void* data, const NetworkSession& settings, const Net::SceneCredentials* keys, Vec3 axes) {
        Adapter::debugGame(data).scenes.networkOverride(settings);
        Adapter::debugGame(data).scenes.networkCredentials(keys);
        { Adapter::debugGame(data).scenes.network().active() } -> std::convertible_to<bool>;
        { Adapter::debugGame(data).scenes.network().local() } -> std::same_as<Address>;
        { Adapter::debugGame(data).scenes.networkInput(axes) } -> std::same_as<Status>;
    }) {
        return {
            ProjectNetwork::revision,
            [](void* data, const NetworkSession& settings, const Net::SceneCredentials* keys) -> Status {
                if (!data) return fail("Missing Play instance");
                if (!settings.valid()) return fail("Invalid project network settings");
                auto& scenes = Adapter::debugGame(data).scenes;
                if (scenes.network().active()) return fail("Configure project networking before starting Play");
                scenes.networkOverride(settings);
                scenes.networkCredentials(keys);
                return {};
            },
            [](void* data) -> Address {
                if (!data) return fail("Missing Play instance");
                const auto& session = Adapter::debugGame(data).scenes.network();
                if (!session.active()) return fail("The selected scene did not activate a NetworkSession");
                return session.local();
            },
            [](void* data, Vec3 axes) -> Status {
                if (!data) return fail("Missing Play instance");
                if (const auto& routes = Adapter::devices(data); routes && routes->automatic()) {
                    if (!(axes.x >= -1 && axes.x <= 1 && axes.y >= -1 && axes.y <= 1 && axes.z >= -1 && axes.z <= 1))
                        return fail("Network input axes must be in [-1, 1]");
                    axes = PlayerRouting::encode(axes);
                }
                return Adapter::debugGame(data).scenes.networkInput(axes);
            },
            [](void* data, std::string_view name, unsigned player, bool automatic) -> Status {
                if (!data) return fail("Missing Play instance");
                auto mode = PlayerRouting::mode(name);
                if (!mode) return fail(mode.error());
                using Mode = PlayerRouting::Mode;
                if (*mode == Mode::Client && (!player || player > PlayerRouting::players))
                    return fail("Client input requires a player from 1 to 8");
                auto& scenes = Adapter::debugGame(data).scenes;
                if (scenes.network().active()) return fail("Configure input devices before starting Play");
                const bool host = *mode == Mode::Host;
                if (automatic && !host && *mode != Mode::Server && *mode != Mode::Client)
                    return fail("Automatic network controls require a server, host or client");
#if !ALPHA_GAMEPAD
                if (*mode == Mode::KeyboardPad || *mode == Mode::Pads) return fail("This Play module has no gamepad support");
#endif
                if constexpr (requires { scenes.networkHost(host); }) scenes.networkHost(host);
                else if (host) return fail("These scenes cannot reserve a host player");
                if (automatic) {
                    constexpr unsigned schema = 0x50414401u; // PAD v1
                    if constexpr (requires { { scenes.networkSimulation(schema, routePlayerInput) } -> std::same_as<Status>; }) {
                        if (auto s = scenes.networkSimulation(schema, routePlayerInput); !s) return s;
                    } else return fail("These scenes do not support automatic controls");
                }
                Adapter::devices(data) = std::make_unique<PlayerRouting>(*mode, player, automatic);
                return {};
            },
            members
        };
    } else {
        static constexpr auto message = "This game's scenes do not support project networking";
        return {
            ProjectNetwork::revision,
            [](void*, const NetworkSession&, const Net::SceneCredentials*) -> Status { return fail(message); },
            [](void*) -> Address { return fail(message); },
            [](void*, Vec3) -> Status { return fail(message); },
            [](void*, std::string_view, unsigned, bool) -> Status { return fail(message); },
            members
        };
    }
}
}
