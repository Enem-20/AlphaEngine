#pragma once
#include <Alpha/Engine/NetworkPackets.hpp>

namespace Alpha::Engine::Net {

// Opt in by declaring the same Messages alias on both game rule sets.
// Calls go to the host, events go to a single session endpoint.
// Independent bounded queues keep reliable work off the snapshot critical path.
template<class CallType, class EventType, unsigned Capacity = 8, unsigned RetrySteps = 4>
struct Reliable {
    using Call = CallType;
    using Event = EventType;
    static constexpr unsigned capacity = Capacity, retry = RetrySteps;
    static_assert(Capacity && RetrySteps);
};

namespace reliable {

struct Empty {};
template<class Game> consteval auto policy() {
    if constexpr (requires { typename Game::Messages; }) return typename Game::Messages{};
    else return Empty{};
}

struct Receipt {
    static constexpr auto type = "Alpha.Net.Receipt.v1";
    unsigned session{};
    std::uint64_t ticket{};
    unsigned sequence{};
    bool call{};
};

template<class T> struct Delivery {
    static constexpr auto type = "Alpha.Net.Delivery.v1";
    Receipt header;
    T payload;
};

template<class Policy, bool Client>
class Channel {
    using Out = std::conditional_t<Client, typename Policy::Call, typename Policy::Event>;
    using In = std::conditional_t<Client, typename Policy::Event, typename Policy::Call>;
    std::array<Out, Policy::capacity> queue_{};
    unsigned head_{}, count_{}, wait_{}, sent_{}, received_{};
    bool active_{};

public:
    void clear() {
        head_ = count_ = wait_ = sent_ = received_ = 0;
        active_ = false;
    }
    unsigned pending() const { return count_; }
    [[nodiscard]] Status enqueue(const Out& value) {
        if (count_ == Policy::capacity) return fail("Reliable message queue full");
        queue_[(head_ + count_) % Policy::capacity] = value;
        ++count_;
        return {};
    }

    // One outstanding sequence per direction. An ACK must match the active
    // message, including after retries, sequence wrap, and reconnection.
    Status flush(unsigned session, std::uint64_t ticket, Metrics& metrics, auto send) {
        if (!count_ || !ticket) return {};
        if (wait_) { --wait_; return {}; }
        const Delivery<Out> packet{{session, ticket, sent_ + 1u, Client}, queue_[head_]};
        if (auto s = send(packet); !s) return s;
        if (active_) ++metrics.retries;
        else ++metrics.reliableSent;
        wait_ = Policy::retry - 1;
        active_ = true;
        return {};
    }

    Status filter(transport::Bytes& bytes, unsigned session, std::uint64_t ticket, Metrics& metrics,
                  auto deliver, auto acknowledge) {
        auto reject = [&]() -> Status { ++metrics.rejected; return {}; };
        auto matches = [&](const Receipt& r, bool call) {
            return session && ticket && r.session == session && r.ticket == ticket && r.call == call;
        };
        if (transport::tagged<Receipt>(bytes)) {
            auto receipt = Packet<Receipt>::decode(bytes);
            bytes = {};
            if (!receipt || !matches(*receipt, Client)) return reject();
            if (!active_ || receipt->sequence != sent_ + 1u) { ++metrics.stale; return {}; }
            head_ = (head_ + 1) % Policy::capacity;
            --count_;
            ++sent_;
            wait_ = 0;
            active_ = false;
        } else if (transport::tagged<Delivery<In>>(bytes)) {
            auto packet = Packet<Delivery<In>>::decode(bytes);
            bytes = {};
            if (!packet || !matches(packet->header, !Client)) return reject();
            const unsigned seq = packet->header.sequence;
            if (seq == received_ + 1u) {
                // Invalid game data is discarded and ACKed. A malformed
                // payload cannot stall all later messages on this channel.
                if (deliver(packet->payload)) ++metrics.reliableReceived;
                else ++metrics.rejected;
                received_ = seq;
            } else if (seq != received_) {
                ++metrics.stale;
                return {};
            }
            // A repeated delivery indicates that the first ACK was lost.
            return acknowledge(packet->header);
        }
        return {};
    }
};

template<class Policy, unsigned Players>
struct Outboxes {
    struct Peer {
        Channel<Policy, false> channel;
        unsigned id{}, session{};
        std::uint64_t ticket{};

        void bind(unsigned nextId, unsigned epoch, std::uint64_t value) {
            if (id != nextId || session != epoch || ticket != value) channel.clear();
            id = nextId;
            session = epoch;
            ticket = value;
        }
    };
    std::array<Peer, Players> peers{};
};

} // namespace reliable
} // namespace Alpha::Engine::Net
