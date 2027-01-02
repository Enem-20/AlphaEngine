#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/SceneSecurity.hpp>
#include <cstring>
#include <memory>
#include <utility>

namespace Alpha::Engine::Net {

// Encrypted transport for Net::Server and Net::Client. The regular command,
// delta, RPC and fragmentation codecs operate on a reduced plaintext MTU.
// Only sealed datagrams enter the simulator, including delayed challenges.
class SecureDatagram {
    using Protection = scene_security::Protection;
    using Identity = scene_security::Identity;
    using Bytes = scene_security::Bytes;
    struct Route {
        Endpoint endpoint{};
        Identity identity{};
        scene_security::Window received{};
        unsigned session{};
    };
    struct State {
        Datagram socket;
        Protection protection;
        Endpoint server{};
        unsigned session{};
        std::array<Route, 8> routes{};
        Endpoint sender{};
        Protection::Incoming incoming{};
        std::array<unsigned char, Datagram::mtu> sealed;

        Route* route(Endpoint endpoint) {
            for (auto& item : routes) if (item.session && item.endpoint == endpoint) return &item;
            return nullptr;
        }
    };
    std::unique_ptr<State> state_;

    Status start(Endpoint local, Endpoint server, unsigned player, const SceneCredentials* credentials) {
        auto next = std::make_unique<State>();
        if (auto s = next->protection.start(player, credentials, Protection::Protocol::authority); !s) return s;
        if (auto s = next->socket.open(local); !s) return s;
        next->server = server;
        state_ = std::move(next);
        return {};
    }
public:
    static constexpr unsigned mtu = Protection::mtu;

    [[nodiscard]] Status openServer(Endpoint local, const SceneCredentials* credentials = nullptr) {
        return start(local, {}, 0, credentials);
    }
    [[nodiscard]] Status openClient(Endpoint server, unsigned player, const SceneCredentials* credentials = nullptr) {
        if (!player || player > 8 || !server.port || !server.address || (server.address >> 24) >= 224)
            return fail("Invalid server address or credential slot");
        const auto local = (server.address >> 24) == 127 ? Endpoint::loopback(0) : Endpoint{};
        return start(local, server, player, credentials);
    }
    [[nodiscard]] Result<Endpoint> local() const {
        if (!state_) return fail("Closed secure socket");
        return state_->socket.local();
    }
    std::uint64_t ticket() const { return state_ ? state_->protection.ticket() : 0; }
    void close() { state_.reset(); }

    // Net::Server/Client hooks. Do not bind a player until the authority
    // has validated its ticket, command sequence, input and return address.
    [[nodiscard]] Status begin(Endpoint server, unsigned session) {
        if (!state_ || server != state_->server || bool(session) != bool(server.port))
            return fail("Secure socket is closed or configured for a different peer");
        if (state_->session && session != state_->session) state_->protection.refresh();
        state_->session = session;
        return {};
    }
    Datagram& datagrams() { return state_->socket; }
    [[nodiscard]] bool unprotect(Endpoint from, std::span<unsigned char>& packet) {
        auto received = std::exchange(packet, {});
        if (!state_) return false;
        auto& state = *state_;
        Protection::Incoming incoming;
        if (!from.port || !from.address || (from.address >> 24) >= 224 ||
            (state.session && state.server != from) || !state.protection.open(received, incoming)) return false;
        if (!state.session) {
            auto& route = state.routes[incoming.identity.player - 1];
            const bool accepted = route.session
                ? route.endpoint == from && (route.identity != incoming.identity || route.received.admit(incoming.number))
                : !state.route(from);
            if (!accepted) {
                std::memset(received.data(), 0, received.size());
                return false;
            }
            state.sender = from;
            state.incoming = incoming;
        }
        packet = received;
        return true;
    }
    bool established(Endpoint from) const {
        const auto* route = state_->route(from);
        return route && route->identity == state_->incoming.identity;
    }
    bool admits(Endpoint from, unsigned session, unsigned previous) const {
        const auto* route = state_->route(from);
        if (!route || route->identity == state_->incoming.identity) return true;
        // A changed client nonce is legal only on explicit reconnect.
        // Authority also checks the previously issued ticket.
        return previous == route->session && session != previous;
    }
    void accepted(Endpoint from, unsigned session) {
        const auto& incoming = state_->incoming;
        auto& route = state_->routes[incoming.identity.player - 1];
        if (!route.session || route.identity != incoming.identity) {
            route = {from, incoming.identity};
            route.received.admit(incoming.number);
        }
        route.session = session;
    }
    void expire(auto connected) {
        for (auto& route : state_->routes)
            if (route.session && !connected(route.endpoint)) route = {};
    }
    [[nodiscard]] Result<Bytes> protect(Endpoint to, Bytes payload) {
        auto& state = *state_;
        Identity recipient;
        if (state.session) {
            if (to != state.server) return fail("Unexpected protected destination");
            recipient = state.protection.local();
        } else if (auto* route = state.route(to)) recipient = route->identity;
        else if (to == state.sender) recipient = state.incoming.identity; // pending challenge
        else return fail("No authenticated route for peer");
        auto size = state.protection.seal(recipient, payload, state.sealed);
        if (!size) return fail(size.error());
        return Bytes{state.sealed.data(), *size};
    }
};
}
#endif
