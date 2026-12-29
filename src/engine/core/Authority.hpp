#pragma once
#include <Alpha/Engine/Datagram.hpp>
#include <Alpha/Engine/Replication.hpp>

namespace Alpha::Engine::Net {

// Fixed-tick host for small sessions on a trusted LAN. Transport and
// simulation are independent: accept any number of packets between ticks,
// but never simulate more than one command per player per tick.
template<class State, class Input, unsigned Players, unsigned Bundle = 4>
class Authority {
public:
    using Request = Commands<Input, Bundle>;
    using Update = Snapshot<State, Players>;
private:
    struct Peer {
        Endpoint address{};
        unsigned session{}, id{}, ack{}, seen{};
        std::uint64_t object{};
        Input input{};
        bool ready{};
    };
    std::array<Peer, Players> peers_{};
    unsigned tick_{}, serial_{};

public:
    [[nodiscard]] Status accept(auto& runtime, Endpoint from, const Request& message,
                                auto validate, auto spawn) {
        if (!from.address || !from.port || !message.session || !message.count || message.count > Bundle)
            return fail("Invalid player command");
        Peer* peer{};
        Peer* freeSlot{};
        for (auto& p : peers_) {
            if (!p.id) freeSlot = &p;
            else if (p.address == from) peer = &p;
        }
        if (peer && peer->session != message.session) return fail("Session already in use");
        const unsigned expected = peer ? peer->ack + 1 : 1;
        const unsigned index = expected - message.first;
        if (index >= message.count || !validate(message.inputs[index])) return fail("Invalid input or sequence");
        if (!peer) {
            if (!freeSlot || serial_ == ~0u) return fail("Server full");
            auto object = spawn(runtime, serial_ + 1);
            if (!object) return fail(object.error());
            if (!*object) return fail("Missing player object");
            peer = freeSlot;
            *peer = {from, message.session, ++serial_, 0, tick_, (*object)->id()};
        }
        if (!peer->ready) {
            peer->input = message.inputs[index];
            peer->ready = true;
        }
        peer->seen = tick_;
        return {};
    }

    [[nodiscard]] Status tick(auto& runtime, unsigned timeout, auto step, auto capture, auto publish) {
        Update result{};
        result.tick = ++tick_;
        for (auto& peer : peers_) {
            if (!peer.id) continue;
            auto* object = runtime.findObject(peer.object);
            if (!object || (timeout && tick_ - peer.seen > timeout)) {
                if (object)
                    if (auto s = runtime.destroyObject(peer.object); !s) return s;
                peer = {};
                continue;
            }
            if (peer.ready) {
                step(*object, peer.input);
                ++peer.ack;
                peer.ready = false;
            }
        }
        // Capture after simulation so that interacting entities share a tick.
        for (const auto& peer : peers_)
            if (peer.id) {
                auto* object = runtime.findObject(peer.object);
                if (!object || !result.add(peer.id, capture(*object))) return fail("Invalid player snapshot");
            }
        Status status{};
        for (const auto& peer : peers_)
            if (peer.id) {
                result.session = peer.session;
                result.owner = peer.id;
                result.ack = peer.ack;
                if (auto s = publish(peer.address, result); !s) status = std::move(s);
            }
        return status;
    }
};
}
