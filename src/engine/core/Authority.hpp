#pragma once
#include <Alpha/Engine/Datagram.hpp>
#include <Alpha/Engine/Replication.hpp>

namespace Alpha::Engine::Net {

// Fixed-tick host for small sessions on a trusted LAN. Transport and
// simulation are independent: accept any number of packets between ticks,
// but never simulate more than one command per player per tick.
template<class State, class Input, unsigned Players, unsigned Bundle = 4>
class Authority {
    static_assert(Players > 0);
public:
    using Request = Commands<Input, Bundle>;
    using Update = Snapshot<State, Players>;
private:
    struct Peer {
        Endpoint address{};
        unsigned session{}, id{}, ack{}, seen{};
        std::uint64_t object{};
        // The sender repeats a contiguous prefix. Never overwrite an
        // already admitted command when a duplicate arrives.
        std::array<Input, Bundle> queue{};
        unsigned buffered{}, head{}, echo{};
        std::uint64_t ticket{};
    };
    std::array<Peer, Players> peers_{};
    unsigned tick_{}, serial_{}, reconnects_{};

public:
    unsigned tick() const { return tick_; }
    unsigned peers() const {
        unsigned count{};
        for (const auto& peer : peers_) if (peer.id) ++count;
        return count;
    }
    unsigned reconnects() const { return reconnects_; }
    unsigned slot(Endpoint from) const {
        for (unsigned i = 0; i < Players; ++i)
            if (peers_[i].id && peers_[i].address == from) return i;
        return Players;
    }
    bool connected(Endpoint from) const { return slot(from) < Players; }
    unsigned player(unsigned index) const { return index < Players ? peers_[index].id : 0; }
    [[nodiscard]] Status accept(auto& runtime, Endpoint from, const Request& message,
                                auto validate, auto spawn) {
        if (!from.address || (from.address >> 24) >= 224 || !from.port || !message.session ||
            !message.count || message.count > Bundle)
            return fail("Invalid player command");
        Peer* peer{};
        Peer* freeSlot{};
        for (auto& p : peers_) {
            if (!p.id) freeSlot = &p;
            else if (p.address == from) peer = &p;
        }
        // A reconnect is bound to the same endpoint and current session.
        // A delayed packet from a retired session cannot replace its successor.
        const bool reconnect = peer && peer->session != message.session;
        if (peer && peer->ticket != message.ticket) return fail("Invalid session ticket");
        if (reconnect && peer->session != message.previousSession) return fail("Session already in use");
        const unsigned expected = peer && !reconnect ? peer->ack + 1 : 1;
        const unsigned index = expected - message.first;
        if (index >= message.count || ((!peer || reconnect) && message.first != 1))
            return fail("Invalid sequence");
        for (unsigned i = 0; i < message.count; ++i)
            if (!validate(message.inputs[i])) return fail("Invalid input");
        if (!peer) {
            if (!freeSlot || serial_ == ~0u) return fail("Server full");
            auto object = spawn(runtime, serial_ + 1);
            if (!object) return fail(object.error());
            if (!*object) return fail("Missing player object");
            peer = freeSlot;
            *peer = {from, message.session, ++serial_, 0, tick_, (*object)->id()};
            peer->ticket = message.ticket;
        } else if (reconnect) {
            peer->session = message.session;
            peer->ack = peer->buffered = 0;
            ++reconnects_;
        }
        while (peer->buffered < message.count - index) {
            peer->queue[(peer->head + peer->buffered) % Bundle] = message.inputs[index + peer->buffered];
            ++peer->buffered;
        }
        peer->echo = message.stamp;
        peer->seen = tick_;
        return {};
    }

    template<class Observe = decltype([](const Update&) {}), class Idle = decltype([](auto&) { return Status{}; })>
    [[nodiscard]] Status tick(auto& runtime, unsigned timeout, auto step, auto capture, auto publish,
                              Observe observe = {}, Idle idle = {}) {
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
            if (peer.buffered) {
                const auto& input = peer.queue[peer.head];
                if constexpr (std::is_void_v<decltype(step(*object, input))>) step(*object, input);
                else if (auto s = step(*object, input); !s) return s;
                ++peer.ack;
                peer.head = (peer.head + 1) % Bundle;
                --peer.buffered;
            } else if (auto s = idle(*object); !s) return s;
        }
        // Capture after simulation so that interacting entities share a tick.
        for (const auto& peer : peers_)
            if (peer.id) {
                auto* object = runtime.findObject(peer.object);
                if (!object) return fail("Missing player object");
                if constexpr (std::is_same_v<decltype(capture(*object)), Result<State>>) {
                    auto state = capture(*object);
                    if (!state) return fail(state.error());
                    if (!result.add(peer.id, *state)) return fail("Invalid player snapshot");
                } else if (!result.add(peer.id, capture(*object))) return fail("Invalid player snapshot");
            }
        observe(result);
        Status status{};
        for (const auto& peer : peers_)
            if (peer.id) {
                result.session = peer.session;
                result.owner = peer.id;
                result.ack = peer.ack;
                result.echo = peer.echo;
                result.ticket = peer.ticket;
                if (auto s = publish(peer.address, result); !s) status = std::move(s);
            }
        return status;
    }
};
}
