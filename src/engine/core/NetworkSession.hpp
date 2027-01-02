#pragma once

#include <Alpha/Engine/Authority.hpp>
#include <Alpha/Engine/NetworkDelta.hpp>
#include <Alpha/Engine/NetworkSimulation.hpp>
#include <Alpha/Engine/NetworkReliable.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/FrameProfiler.hpp>
#endif

namespace Alpha::Engine::Net {

// Fixed-size, chronological samples. The server may keep only hit volumes,
// while a client needs the selected fields of the last few visible frames.
template<class State, unsigned Players, unsigned Depth>
class History {
    static_assert(Depth > 0);
    using Frame = Snapshot<State, Players>;
    std::array<Frame, Depth> frames_{};
    unsigned cursor_{}, count_{};

public:
    void clear() { count_ = cursor_ = 0; }
    const Frame* latest() const { return count_ ? &frames_[cursor_] : nullptr; }
    const Frame* at(unsigned tick) const {
        for (unsigned i = 0; i < count_; ++i)
            if (frames_[i].tick == tick) return &frames_[i];
        return nullptr;
    }
    // Read-only lag compensation. Requests older than the server's budget
    // or in the future are rejected, including across counter wraparound.
    const Frame* rewind(unsigned now, unsigned requested, unsigned maxAge = Depth) const {
        if (now - requested > maxAge || newer(requested, now)) return nullptr;
        return at(requested);
    }
    void push(const Frame& frame) {
        cursor_ = count_ ? (cursor_ + 1) % Depth : 0;
        frames_[cursor_] = frame;
        if (count_ < Depth) ++count_;
    }
    // Clamp to available samples. Never extrapolate through a wall or
    // interpolate a new occupant of a slot from the previous player's state.
    auto interval(unsigned tick, float fraction = 0) const {
        delta::Interval<Frame> bounds{.tick = tick, .fraction = fraction};
        for (unsigned i = 0; i < count_; ++i) bounds.include(frames_[i]);
        return bounds;
    }
    State sample(unsigned tick, const typename Frame::Entity& current, auto blend) const {
        return interval(tick).sample(current, blend);
    }
};

namespace transport {
// A protected session seals before delay/loss simulation and authenticates
// before any parser sees a byte. Plain socket users keep the original path.
using ReceiveBuffer = std::span<unsigned char>;

template<class Socket>
concept OpensInPlace = requires(Socket& socket, Endpoint endpoint, ReceiveBuffer& packet) {
    socket.unprotect(endpoint, packet);
};

template<class Socket>
concept ProtectedSocket = requires(Socket& socket, Endpoint endpoint, Bytes& bytes) {
    socket.datagrams();
    socket.protect(endpoint, bytes);
    requires OpensInPlace<Socket> || requires { socket.unprotect(endpoint, bytes); };
};
auto& wire(auto& socket) {
    if constexpr (ProtectedSocket<decltype(socket)>) return socket.datagrams();
    else return socket;
}

struct Challenge {
    static constexpr auto type = "Alpha.Net.Challenge.v1";
    unsigned session{};
    std::uint64_t ticket{};
};

inline Traffic* traffic(auto& runtime) {
#if !ALPHA_PS1
    return FrameProfiler::componentTraffic(runtime);
#else
    return nullptr;
#endif
}

Status dispatch(Link& link, auto& socket, Endpoint to, Metrics& metrics, Bytes bytes) {
    if constexpr (ProtectedSocket<decltype(socket)>) {
        auto encoded = socket.protect(to, bytes);
        if (!encoded) return fail(encoded.error());
        bytes = *encoded;
    }
    if (auto s = link.send(wire(socket), to, bytes, metrics); !s) return s;
    ++metrics.sentPackets;
    metrics.sentBytes += bytes.size();
    return {};
}

Status send(Link& link, auto& socket, Endpoint to, Metrics& metrics, auto encode) {
    unsigned char bytes[std::remove_reference_t<decltype(socket)>::mtu];
    auto length = encode(std::span{bytes});
    if (!length) return fail(length.error());
    return dispatch(link, socket, to, metrics, {bytes, *length});
}

template<class Message>
Status send(Link& link, auto& socket, Endpoint to, const Message& message, Metrics& metrics) {
    return send(link, socket, to, metrics, [&](auto bytes) { return Packet<Message>::encode(message, bytes); });
}

// Only the authentication stage can mutate the receive buffer. Filters and
// decoders see read-only spans, including reassembled multi-packet messages.
inline Bytes authenticate(auto& socket, Endpoint from, ReceiveBuffer buffer) {
    if constexpr (!ProtectedSocket<decltype(socket)>) return buffer;
    else if constexpr (OpensInPlace<decltype(socket)>) {
        if (socket.unprotect(from, buffer)) return buffer;
    } else {
        // Library transports may provide a separate authenticated view.
        Bytes payload = buffer;
        if (socket.unprotect(from, payload)) return payload;
    }
    return {};
}

template<class Message, class Decode = decltype(&Packet<Message>::decode),
         class Filter = decltype([](Endpoint, Bytes&) { return Status{}; }),
         class Open = decltype([](ReceiveBuffer&) { return true; })>
Status drain(auto& socket, Metrics& metrics, auto accept, Endpoint expected = {}, Decode decode = Packet<Message>::decode,
             Filter filter = {}, Open open = {}) {
    auto& source = wire(socket);
    unsigned char bytes[std::remove_reference_t<decltype(source)>::mtu];
    // Bound the work even when the receive queue never empties.
    for (unsigned i = 0; i < 64; ++i) {
        Endpoint from;
        auto length = source.receive(from, bytes);
        if (!length) { ++metrics.rejected; continue; }
        if (!*length) break;
        ++metrics.receivedPackets;
        metrics.receivedBytes += *length;
        if ((expected.port && expected != from) || *length > sizeof(bytes)) { ++metrics.rejected; continue; }
        ReceiveBuffer received{bytes, *length};
        if (!open(received)) { ++metrics.rejected; continue; }
        Bytes payload = authenticate(socket, from, received);
        if (payload.empty()) { ++metrics.rejected; continue; }
        if (auto s = filter(from, payload); !s) return s;
        if (payload.empty()) continue;
        if constexpr (requires { accept(from, Challenge{}); }) {
            if (tagged<Challenge>(payload)) {
                auto challenge = Packet<Challenge>::decode(payload);
                if (!challenge) { ++metrics.rejected; continue; }
                if (auto s = accept(from, *challenge); !s) return s;
                continue;
            }
        }
        auto packet = decode(payload);
        if (!packet) { ++metrics.rejected; continue; }
        if (auto s = accept(from, *packet); !s) return s;
    }
    return {};
}
}

template<class Game, unsigned Players, unsigned Bundle = 16>
class Server {
    using State = typename Game::State;
    using Host = Authority<State, typename Game::Input, Players, Bundle>;
    using Components = Projection<State>;
    using Policy = decltype(delta::policy<Game, Players>());
    using Wire = DeltaPacket<State, Policy>;
    using Messages = decltype(reliable::policy<Game>());
    static constexpr bool messaging = !std::is_same_v<Messages, reliable::Empty>;
    [[no_unique_address]] std::conditional_t<messaging, reliable::Outboxes<Messages, Players>, reliable::Empty> messages_;
    using RequestWire = std::conditional_t<Policy::depth != 0, delta::Commands<typename Host::Request>, typename Host::Request>;
    [[no_unique_address]] std::conditional_t<Policy::depth != 0, delta::Sender<Wire, Players>, delta::Empty> updates_;
    [[no_unique_address]] transport::Link link_;
    Host host_;
    Metrics metrics_;
    struct Offer {
        Endpoint address{};
        transport::Challenge challenge{};
        unsigned tick{};
    };
    std::array<Offer, Players> offers_{};
    unsigned nextOffer_{};

public:
    using Request = RequestWire;
    using Update = typename Host::Update;
    const Metrics& metrics() const { return metrics_; }
    unsigned omitted() const requires (Policy::depth != 0) { return updates_.omitted; }
    [[nodiscard]] Status event(unsigned player, const auto& value) requires messaging {
        for (unsigned i = 0; player && i < Players; ++i)
            if (host_.player(i) == player) return messages_.peers[i].channel.enqueue(value);
        return fail("Unknown network player");
    }

    [[nodiscard]] Status tick(auto& runtime, auto& socket, Game& game, auto&& issueTicket, unsigned timeout = 300) {
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Network", "Server");
#endif
        if constexpr (transport::ProtectedSocket<decltype(socket)>)
            if (auto s = socket.begin({}, 0); !s) return s;
        if (auto s = link_.advance(transport::wire(socket), runtime, transport::Link::milliseconds()); !s) return s;
        auto incoming = [&](Endpoint from, const Request& packet) -> Status {
            const auto& request = [&]() -> const typename Host::Request& {
                if constexpr (Policy::depth) return packet.commands;
                else return packet;
            }();
            if constexpr (transport::ProtectedSocket<decltype(socket)>)
                if (!socket.admits(from, request.session, request.previousSession)) {
                    ++metrics_.rejected;
                    return {};
                }
            // Prove return reachability before allocating a player or
            // publishing a large snapshot. This is not authentication.
            Offer* offer{};
            if (!host_.connected(from)) {
                if (!request.session || !from.port || !from.address || (from.address >> 24) >= 224 ||
                    request.first != 1 || !request.count || request.count > Bundle) {
                    ++metrics_.rejected;
                    return {};
                }
                for (unsigned i = 0; i < request.count; ++i)
                    if (!game.valid(request.inputs[i])) { ++metrics_.rejected; return {}; }
                for (auto& candidate : offers_)
                    if (candidate.address == from && candidate.challenge.session == request.session &&
                        host_.tick() - candidate.tick < 120) offer = &candidate;
                const bool fresh = !offer;
                if (fresh) {
                    const std::uint64_t ticket = issueTicket();
                    if (!ticket) return fail("Missing network ticket");
                    offer = &offers_[nextOffer_];
                    nextOffer_ = (nextOffer_ + 1) % Players;
                    *offer = {from, {request.session, ticket}, host_.tick()};
                }
                if (fresh || request.ticket != offer->challenge.ticket)
                    return transport::send(link_, socket, from, offer->challenge, metrics_);
            }
            Status creation{};
            auto spawn = [&](auto& world, unsigned id) {
                using Object = decltype(world.findObject(0));
                Object object{};
                creation = world.withObjectRollback([&]() -> Status {
                    auto result = game.spawn(world, id);
                    if (!result) return fail(result.error());
                    object = *result;
                    if (!object || !Components::ready(*object, State{})) return fail("Incomplete network player");
                    return {};
                });
                return creation ? Result<Object>(object) : Result<Object>(fail(creation.error()));
            };
            if (!host_.accept(runtime, from, request, [&](auto input) { return game.valid(input); }, spawn))
                ++metrics_.rejected;
            else {
                if constexpr (transport::ProtectedSocket<decltype(socket)>) socket.accepted(from, request.session);
                if (offer) *offer = {};
                if constexpr (messaging) {
                    const auto slot = host_.slot(from);
                    messages_.peers[slot].bind(host_.player(slot), request.session, request.ticket);
                }
                if constexpr (Policy::depth)
                    updates_.peers[host_.slot(from)].received = packet.received;
            }
            return creation;
        };
        auto filter = [&](Endpoint from, transport::Bytes& bytes) -> Status {
            if constexpr (messaging) {
                if constexpr (transport::ProtectedSocket<decltype(socket)>)
                    if (!socket.established(from)) return {};
                const auto slot = host_.slot(from);
                if (slot == Players) return {};
                auto& peer = messages_.peers[slot];
                auto deliver = [&](const auto& call) {
                    if (!game.valid(call)) return false;
                    game.rpc(runtime, peer.id, call);
                    return true;
                };
                auto ack = [&](const auto& receipt) { return transport::send(link_, socket, from, receipt, metrics_); };
                return peer.channel.filter(bytes, peer.session, peer.ticket, metrics_, deliver, ack);
            } else return {};
        };
        if (auto s = transport::drain<Request>(socket, metrics_, incoming, {}, Packet<Request>::decode, filter); !s) return s;
        auto step = [&](auto& object, const auto& input) -> Status {
            auto state = Components::capture(object);
            if (!state) return fail(state.error());
            if (auto s = game.step(*state, input); !s) return s;
            if (auto s = Components::apply(object, *state); !s) return s;
            if constexpr (requires { game.action(object, input, host_.tick()); })
                game.action(object, input, host_.tick());
            return {};
        };
        auto capture = [&](auto& object) { return Components::capture(object); };
        metrics_.worldObjects = 0;
        auto publish = [&](Endpoint to, const Update& update) -> Status {
            if constexpr (messaging) {
                auto& channel = messages_.peers[host_.slot(to)].channel;
                auto emit = [&](const auto& packet) { return transport::send(link_, socket, to, packet, metrics_); };
                if (auto s = channel.flush(update.session, update.ticket, metrics_, emit); !s) return s;
            }
            if constexpr (Policy::depth) {
                auto send = [&](auto encode) {
                    constexpr auto mtu = std::remove_reference_t<decltype(socket)>::mtu;
                    if constexpr (Policy::parts > 1 && Wire::maxSize > mtu) {
                        auto emit = [&](transport::Bytes bytes) {
                            return transport::dispatch(link_, socket, to, metrics_, bytes);
                        };
                        return transport::split<mtu, Wire::maxSize, Policy::parts>(
                            update.session, update.tick, update.ticket, metrics_, encode, emit);
                    } else return transport::send(link_, socket, to, metrics_, encode);
                };
                return updates_.publish(runtime, game, host_.slot(to), update, metrics_, send, transport::traffic(runtime));
            } else {
                if (auto s = transport::send(link_, socket, to, update, metrics_); !s) return s;
                Wire::accountGroup(transport::traffic(runtime), true, update);
                return {};
            }
        };
        auto record = [&](const Update& frame) {
            if constexpr (requires { game.record(frame); }) game.record(frame);
        };
        // Gravity, cooldowns and animation keep advancing when input stops.
        auto idle = [&](auto& object) { return step(object, typename Game::Input{}); };
        auto result = host_.tick(runtime, timeout, step, capture, publish, record, idle);
        if constexpr (transport::ProtectedSocket<decltype(socket)>)
            socket.expire([&](Endpoint ep) { return host_.connected(ep); });
        metrics_.peers = host_.peers();
        metrics_.reconnects = host_.reconnects();
#if !ALPHA_PS1
        FrameProfiler::network(runtime, metrics_);
#endif
        return result;
    }
};

template<class Game, unsigned Players, unsigned Bundle = 16, unsigned Delay = 2, unsigned Capacity = 64>
class Client {
    using State = typename Game::State;
    using Input = typename Game::Input;
    using Components = Projection<State>;
    using Policy = decltype(delta::policy<Game, Players>());
    using Wire = DeltaPacket<State, Policy>;
    using Messages = decltype(reliable::policy<Game>());
    static constexpr bool messaging = !std::is_same_v<Messages, reliable::Empty>;
    [[no_unique_address]] std::conditional_t<messaging, reliable::Channel<Messages, true>, reliable::Empty> messages_;
    using Update = typename Wire::Players;
    using Incoming = std::conditional_t<Policy::depth != 0, typename Wire::Frame, Update>;
    [[no_unique_address]] std::conditional_t<Policy::depth != 0, delta::Receiver<Wire, Policy>, delta::Empty> updates_;
    [[no_unique_address]] transport::Link link_;
    static_assert(Bundle <= Capacity);
    Endpoint server_;
    unsigned session_, previous_{}, silent_{}, view_{};
    std::uint64_t ticket_{};
    Replicas<State, Policy::visible> replicas_;
    Prediction<State, Input, Capacity> prediction_;
    History<State, Policy::visible, Delay + 2> history_;
    Metrics metrics_;

public:
    // Called automatically on tick boundaries. Renderers may also sample
    // between ticks without replaying simulation or touching the wire state.
    [[nodiscard]] Status present(auto& runtime, Game& game, float fraction = 0) {
        if (!(fraction >= 0 && fraction <= 1)) return fail("Invalid network interpolation time");
        const Update* frame = history_.latest();
        if (!frame) return {};
        auto blend = [&](const auto& a, const auto& b, float alpha) { return delta::interpolate(game, a, b, alpha); };
        const auto interval = history_.interval(view_, fraction);
        for (unsigned i = 0; i < frame->count; ++i) {
            const auto& entity = frame->entities[i];
            auto* object = replicas_.find(runtime, entity.id);
            if (!object) return fail("Missing network replica");
            const auto& state = entity.id == frame->owner ? prediction_.value() : interval.sample(entity, blend);
            if (auto s = Components::apply(*object, state); !s) return s;
        }
        if constexpr (Policy::objects) {
            const auto& objects = *world();
            const auto bounds = updates_.history.interval(view_, fraction);
            using Fields = Projection<typename Policy::WorldState>;
            for (unsigned i = 0; i < objects.count; ++i) {
                const auto& entity = objects.entities[i];
                auto* object = findWorld(runtime, entity.id);
                if (!object) return fail("Missing world replica");
                if (auto s = Fields::apply(*object, bounds.sample(entity, blend)); !s) return s;
            }
        }
        return {};
    }

    Client(Endpoint server, unsigned session) : updates_(session), server_(server), session_(session), replicas_(session) {}
    const Metrics& metrics() const { return metrics_; }
    [[nodiscard]] Status call(const auto& value) requires messaging { return messages_.enqueue(value); }
    unsigned pendingCalls() const requires messaging { return messages_.pending(); }
    const State& predicted() const { return prediction_.value(); }
    const Update* latest() const { return history_.latest(); }
    unsigned acknowledged() const { return prediction_.acknowledged(); }
    unsigned viewTick() const { return view_; }
    auto* find(auto& runtime, unsigned id) const { return replicas_.find(runtime, id); }
    auto* findWorld(auto& runtime, unsigned id) const requires (Policy::objects != 0) {
        return updates_.objects.find(runtime, id);
    }
    const typename Wire::Objects* world() const requires (Policy::objects != 0) {
        const auto* frame = updates_.history.latest();
        return frame ? &frame->world : nullptr;
    }

    // A new epoch invalidates packets in both directions, even if the
    // server has restarted and reused the original network object IDs.
    [[nodiscard]] Status reconnect(auto& runtime, unsigned session) {
        if (!session || session == session_ || session == previous_) return fail("Expected a fresh session");
        if (auto s = replicas_.reset(runtime, session); !s) return s;
        if constexpr (Policy::depth) {
            if (auto s = updates_.objects.reset(runtime, session); !s) return s;
            updates_.history.clear();
            updates_.resync = false;
            if constexpr (Policy::parts > 1) updates_.assembly.clear();
        }
        if constexpr (messaging) messages_.clear();
        link_.reset();
        metrics_.worldObjects = 0;
        previous_ = session_;
        session_ = session;
        history_.clear();
        prediction_ = Prediction<State, Input, Capacity>();
        silent_ = view_ = metrics_.peers = metrics_.pending = 0;
        metrics_.rttMs = 0;
        metrics_.rttSamples = 0;
        ++metrics_.reconnects;
        return {};
    }

    // The caller supplies a local monotonic millisecond clock. A remote
    // timestamp is only an echo and never controls simulation time.
    [[nodiscard]] Status tick(auto& runtime, auto& socket, Game& game, const Input& input,
                              unsigned nowMs, unsigned timeout = 120) {
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Network", "Client");
#endif
        if (!session_ || !server_.address || !server_.port || !game.valid(input))
            return fail("Invalid network client or input");
        auto step = [&](State& state, const Input& command) { return game.step(state, command); };
        if constexpr (transport::ProtectedSocket<decltype(socket)>)
            if (auto s = socket.begin(server_, session_); !s) return s;
        if (auto s = link_.advance(transport::wire(socket), runtime, nowMs); !s) return s;
        auto receive = [&](const Incoming& message) -> Status {
            const auto& frame = [&]() -> const Update& {
                if constexpr (Policy::depth) return message.players;
                else return message;
            }();
            const Update* prior = history_.latest();
            if (frame.session != session_ || !ticket_ || frame.ticket != ticket_ ||
                (prior && !newer(frame.tick, prior->tick))) {
                ++metrics_.stale;
                return {};
            }
            const State* own = frame.find(frame.owner);
            auto valid = [&](const State& state) { return game.valid(state); };
            if (!own || !frame.owner || (!prior && !frame.ack) ||
                (prior && (prior->owner != frame.owner || frame.ack - prior->ack > frame.tick - prior->tick)) ||
                !prediction_.accepts(frame.ack) || !frame.valid(valid)) {
                ++metrics_.rejected;
                return {};
            }
            auto candidate = prediction_;
            if (!candidate.reconcile(*own, frame.ack, step)) {
                ++metrics_.rejected;
                return {};
            }
            if constexpr (Policy::objects) {
                const auto& world = message.world;
                if (!world.valid([&](const auto& state) { return game.valid(state); })) {
                    ++metrics_.rejected;
                    return {};
                }
                if (auto s = updates_.apply(runtime, game, replicas_, message); !s) return s;
                metrics_.worldObjects = world.count;
            } else {
                auto spawn = [&](auto& world, unsigned id) { return game.spawn(world, id); };
                auto ready = [](auto& object, const State& state) { return Components::ready(object, state); };
                // All states have already been validated. Defer writing them
                // until the last accepted packet of this simulation tick.
                const auto checked = [](const auto&) { return true; };
                if (auto s = replicas_.apply(runtime, frame, checked, spawn, [](auto&, const State&) {}, ready); !s)
                    return s;
            }
            if constexpr (Policy::depth) updates_.remember(message, metrics_, transport::traffic(runtime));
            else Wire::accountGroup(transport::traffic(runtime), false, frame);
            if (prior) {
                metrics_.gaps += frame.tick - prior->tick - 1;
                if (game.different(prediction_.value(), candidate.value())) ++metrics_.corrections;
            }
            if (nowMs - frame.echo < 60000) {
                metrics_.rttMs = float(nowMs - frame.echo);
                ++metrics_.rttSamples;
            }
            metrics_.replayed += candidate.pending();
            metrics_.peers = frame.count;
            if (!prior || prediction_.acknowledged() != frame.ack) silent_ = 0;
            previous_ = 0;
            prediction_ = candidate;
            history_.push(frame);
            if (!prior || newer(frame.tick - Delay, view_)) view_ = frame.tick - Delay;
            return {};
        };
        auto incoming = [&](Endpoint, const auto& message) -> Status {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(message)>, transport::Challenge>) {
                if (latest() || message.session != session_ || !message.ticket) ++metrics_.rejected;
                else ticket_ = message.ticket;
                return {};
            } else return receive(message);
        };
        if (latest() && newer(latest()->tick, view_)) ++view_;
        auto emit = [&](const auto& packet) { return transport::send(link_, socket, server_, packet, metrics_); };
        auto filter = [&](Endpoint, transport::Bytes& bytes) -> Status {
            if constexpr (messaging) {
                auto deliver = [&](const auto& event) {
                    if (!game.valid(event)) return false;
                    game.event(runtime, event);
                    return true;
                };
                if (auto s = messages_.filter(bytes, session_, ticket_, metrics_, deliver, emit); !s) return s;
            }
            if constexpr (Policy::depth && Policy::parts > 1) {
                constexpr auto mtu = std::remove_reference_t<decltype(socket)>::mtu;
                bytes = updates_.assembly.template accept<mtu>(bytes, session_, ticket_, metrics_);
            }
            return {};
        };
        if constexpr (Policy::depth) {
            auto decode = [&](auto bytes) {
                return updates_.decode(bytes, metrics_);
            };
            if (auto s = transport::drain<Incoming>(socket, metrics_, incoming, server_, decode, filter); !s) return s;
        } else if (auto s = transport::drain<Update>(socket, metrics_, incoming, server_, Packet<Update>::decode, filter);
                   !s) return s;
        if (latest() && timeout && ++silent_ > timeout) {
            const unsigned next = session_ + 1;
            if (auto s = reconnect(runtime, next ? next : 1); !s) return s;
            if constexpr (transport::ProtectedSocket<decltype(socket)>)
                if (auto s = socket.begin(server_, session_); !s) return s;
        }
        if (prediction_.pending() < Capacity && !prediction_.push(input, step))
            return fail("Network prediction failed");
        auto request = prediction_.template commands<Bundle>(session_);
        request.stamp = nowMs;
        request.previousSession = previous_;
        request.ticket = ticket_;
        auto result = [&] {
            if constexpr (Policy::depth) {
                delta::Commands<decltype(request)> packet{request, {}};
                if (latest() && !updates_.resync) packet.received = {latest()->tick, true};
                return transport::send(link_, socket, server_, packet, metrics_);
            } else return transport::send(link_, socket, server_, request, metrics_);
        }();
        if (!result) return result;
        if constexpr (messaging) if (latest()) {
            if (auto s = messages_.flush(session_, ticket_, metrics_, emit); !s) return s;
        }
        metrics_.pending = prediction_.pending();
#if !ALPHA_PS1
        FrameProfiler::network(runtime, metrics_);
#endif
        return present(runtime, game);
    }
};

} // namespace Alpha::Engine::Net
