#pragma once

#include <Alpha/Engine/Authority.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>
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
    void push(const Frame& frame) {
        cursor_ = (cursor_ + 1) % Depth;
        frames_[cursor_] = frame;
        if (count_ < Depth) ++count_;
    }
    // Clamp to available samples. Never extrapolate through a wall or
    // interpolate a new occupant of a slot from the previous player's state.
    State sample(unsigned tick, const typename Frame::Entity& current, auto blend) const {
        const Frame* before{};
        const Frame* after{};
        for (unsigned i = 0; i < count_; ++i) {
            const auto& frame = frames_[i];
            if (!newer(frame.tick, tick)) {
                if (!before || newer(frame.tick, before->tick)) before = &frame;
            } else if (!after || newer(after->tick, frame.tick)) after = &frame;
        }
        const State* a = before ? before->find(current.id) : nullptr;
        const State* b = after ? after->find(current.id) : nullptr;
        if (!a) return b ? *b : current.state;
        if (!b || before->tick == tick) return *a;
        return blend(*a, *b, float(tick - before->tick) / float(after->tick - before->tick));
    }
};

namespace transport {
struct Challenge {
    static constexpr auto type = "Alpha.Net.Challenge.v1";
    unsigned session{};
    std::uint64_t ticket{};
};

template<class Message>
Status send(auto& socket, Endpoint to, const Message& message, Metrics& metrics) {
    unsigned char bytes[std::remove_reference_t<decltype(socket)>::mtu];
    auto length = Packet<Message>::encode(message, bytes);
    if (!length) return fail(length.error());
    if (auto s = socket.send(to, {bytes, *length}); !s) return s;
    ++metrics.sentPackets;
    metrics.sentBytes += *length;
    return {};
}

template<class Message>
Status drain(auto& socket, Metrics& metrics, auto accept, Endpoint expected = {}) {
    unsigned char bytes[std::remove_reference_t<decltype(socket)>::mtu];
    // Bound the work even when the receive queue never empties.
    for (unsigned i = 0; i < 64; ++i) {
        Endpoint from;
        auto length = socket.receive(from, bytes);
        if (!length) { ++metrics.rejected; continue; }
        if (!*length) break;
        ++metrics.receivedPackets;
        metrics.receivedBytes += *length;
        if ((expected.port && expected != from) || *length > sizeof(bytes)) { ++metrics.rejected; continue; }
        if constexpr (requires { accept(from, Challenge{}); }) {
            if (*length == FixedReader::headerSize + sizeof(unsigned) + sizeof(std::uint64_t)) {
                auto challenge = Packet<Challenge>::decode({bytes, *length});
                if (!challenge) { ++metrics.rejected; continue; }
                if (auto s = accept(from, *challenge); !s) return s;
                continue;
            }
        }
        auto packet = Packet<Message>::decode({bytes, *length});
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
    using Request = typename Host::Request;
    using Update = typename Host::Update;
    const Metrics& metrics() const { return metrics_; }

    [[nodiscard]] Status tick(auto& runtime, auto& socket, Game& game, auto&& issueTicket, unsigned timeout = 300) {
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Network", "Server");
#endif
        auto incoming = [&](Endpoint from, const Request& request) -> Status {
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
                    return transport::send(socket, from, offer->challenge, metrics_);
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
            else if (offer) *offer = {};
            return creation;
        };
        if (auto s = transport::drain<Request>(socket, metrics_, incoming); !s) return s;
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
        auto publish = [&](Endpoint to, const Update& update) {
            return transport::send(socket, to, update, metrics_);
        };
        auto record = [&](const Update& frame) {
            if constexpr (requires { game.record(frame); }) game.record(frame);
        };
        // Gravity, cooldowns and animation keep advancing when input stops.
        auto idle = [&](auto& object) { return step(object, typename Game::Input{}); };
        auto result = host_.tick(runtime, timeout, step, capture, publish, record, idle);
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
    using Update = Snapshot<State, Players>;
    static_assert(Bundle <= Capacity);
    Endpoint server_;
    unsigned session_, previous_{}, silent_{}, view_{};
    std::uint64_t ticket_{};
    Replicas<State, Players> replicas_;
    Prediction<State, Input, Capacity> prediction_;
    History<State, Players, Delay + 2> history_;
    Metrics metrics_;

    Status display(auto& runtime, Game& game) {
        const Update* frame = history_.latest();
        if (!frame) return {};
        for (unsigned i = 0; i < frame->count; ++i) {
            const auto& entity = frame->entities[i];
            auto* object = replicas_.find(runtime, entity.id);
            if (!object) return fail("Missing network replica");
            auto blend = [&](const State& a, const State& b, float alpha) { return game.blend(a, b, alpha); };
            const auto& state = entity.id == frame->owner ? prediction_.value() : history_.sample(view_, entity, blend);
            if (auto s = Components::apply(*object, state); !s) return s;
        }
        return {};
    }

public:
    Client(Endpoint server, unsigned session) : server_(server), session_(session), replicas_(session) {}
    const Metrics& metrics() const { return metrics_; }
    const State& predicted() const { return prediction_.value(); }
    const Update* latest() const { return history_.latest(); }
    unsigned acknowledged() const { return prediction_.acknowledged(); }
    unsigned viewTick() const { return view_; }
    auto* find(auto& runtime, unsigned id) const { return replicas_.find(runtime, id); }

    // A new epoch invalidates packets in both directions, even if the
    // server has restarted and reused the original network object IDs.
    [[nodiscard]] Status reconnect(auto& runtime, unsigned session) {
        if (!session || session == session_ || session == previous_) return fail("Expected a fresh session");
        if (auto s = replicas_.reset(runtime, session); !s) return s;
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
        auto receive = [&](const Update& frame) -> Status {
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
            auto spawn = [&](auto& world, unsigned id) { return game.spawn(world, id); };
            auto ready = [](auto& object, const State& state) { return Components::ready(object, state); };
            // All states have already been validated. Defer writing them
            // until the last accepted packet of this simulation tick.
            if (auto s = replicas_.apply(runtime, frame, [](const State&) { return true; }, spawn,
                                         [](auto&, const State&) {}, ready); !s) return s;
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
        if (auto s = transport::drain<Update>(socket, metrics_, incoming, server_); !s) return s;
        if (latest() && timeout && ++silent_ > timeout) {
            const unsigned next = session_ + 1;
            if (auto s = reconnect(runtime, next ? next : 1); !s) return s;
        }
        if (prediction_.pending() < Capacity && !prediction_.push(input, step))
            return fail("Network prediction failed");
        auto request = prediction_.template commands<Bundle>(session_);
        request.stamp = nowMs;
        request.previousSession = previous_;
        request.ticket = ticket_;
        auto result = transport::send(socket, server_, request, metrics_);
        metrics_.pending = prediction_.pending();
#if !ALPHA_PS1
        FrameProfiler::network(runtime, metrics_);
#endif
        if (!result) return result;
        return display(runtime, game);
    }
};

} // namespace Alpha::Engine::Net
