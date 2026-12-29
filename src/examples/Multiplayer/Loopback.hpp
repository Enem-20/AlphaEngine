#pragma once

#include "Arena.hpp"
#include <cstring>

namespace Arena::Loopback {

// A one-packet mailbox, also usable without a socket stack on PS1.
struct Mailbox {
    Net::Endpoint from{};
    unsigned size{};
    unsigned char bytes[256]{};
};

struct Port {
    static constexpr unsigned mtu = sizeof(Mailbox::bytes);
    Net::Endpoint local;
    Mailbox& inbox;
    Mailbox& outbox;
    Status send(Net::Endpoint, std::span<const unsigned char> bytes) {
        if (bytes.size() > mtu || outbox.size) return fail("Full mailbox");
        outbox.from = local;
        outbox.size = unsigned(bytes.size());
        std::memcpy(outbox.bytes, bytes.data(), bytes.size());
        return {};
    }
    Result<unsigned> receive(Net::Endpoint& from, std::span<unsigned char> bytes) {
        const unsigned size = inbox.size;
        inbox.size = 0;
        if (size > bytes.size()) return fail("Short mailbox buffer");
        from = inbox.from;
        std::memcpy(bytes.data(), inbox.bytes, size);
        return size;
    }
};

struct Session {
    Mailbox commands, snapshots;
    Net::Server<Net::Character, 1, 4> server;
    Net::Client<Net::Character, 1, 4, 1, 8> client{Net::Endpoint::loopback(1), 7};
};
static_assert(sizeof(Session) < 2048);

// Both endpoints share a Runtime for this test only. The authority and
// the replica are separate ECS objects. No graphics, sockets or OS clocks.
[[nodiscard]] inline Status run(auto& runtime) {
    Session session;
    Port host{Net::Endpoint::loopback(1), session.commands, session.snapshots};
    Port remote{Net::Endpoint::loopback(2), session.snapshots, session.commands};
    const Physics::Queries3D world(level);
    Net::Character game{world, runner::rig};
    auto issue = [] { return 123u; };
    for (unsigned i = 0; i < 18; ++i) {
        if (i == 4) session.snapshots.size = 0;
        if (auto s = session.client.tick(runtime, remote, game, {127, 0, i == 5}, i * 17); !s) return s;
        if (i == 8) session.commands.size = 0;
        if (auto s = session.server.tick(runtime, host, game, issue, 2); !s) return s;
    }
    const auto& state = session.client.predicted();
    if (session.client.acknowledged() < 14 || !session.client.metrics().gaps ||
        state.pose.position.x < 1 || state.pose.position.y < .5f || state.animation.clip != 3)
        return fail("Loopback prediction failed");
    if (auto s = session.client.reconnect(runtime, 8); !s) return s;
    for (unsigned i = 0; i < 3; ++i) {
        session.snapshots.size = 0;
        if (auto s = session.server.tick(runtime, host, game, issue, 2); !s) return s;
    }
    if (session.server.metrics().peers) return fail("Loopback timeout failed");
    return {};
}

} // namespace Arena::Loopback
