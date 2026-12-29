#pragma once
#include <Alpha/Engine/Replication.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>

namespace Alpha::Engine::Net {

// Opt in with "using Replication = Net::Delta<...>" on both rule sets.
// Visible includes the owner. Objects have an independent, stable ID space.
template<unsigned Visible, class Object = unsigned, unsigned Objects = 0, unsigned Depth = 8>
struct Delta {
    static_assert(Visible > 0);
    using WorldState = Object;
    static constexpr unsigned visible = Visible, objects = Objects, depth = Depth;
};

namespace delta {
template<class Game, unsigned Players>
consteval auto policy() {
    if constexpr (requires { typename Game::Replication; }) {
        static_assert(Game::Replication::depth > 0);
        return typename Game::Replication{};
    } else return Delta<Players, unsigned, 0, 0>{};
}

// Visit serialized scalar leaves in schema order. Never compare record padding,
// and preserve exact floating-point representations, including negative zero.
template<class T, bool Bytes = false> consteval unsigned extent() {
    if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) return Bytes ? sizeof(T) : 1;
    else if constexpr (std::is_bounded_array_v<T>) return std::extent_v<T> * extent<std::remove_extent_t<T>, Bytes>();
    else if constexpr (fixed_detail::arrayExtent<T> != ~std::size_t{})
        return fixed_detail::arrayExtent<T> * extent<typename T::value_type, Bytes>();
    else return []<class... V>(fixed_detail::Members<V...>) {
        return (0u + ... + extent<V, Bytes>());
    }(fixed_detail::Layout<T>{});
}

template<class T> bool visit(T& state, const std::remove_const_t<T>& base, auto& op) {
    using Value = std::remove_const_t<T>;
    if constexpr (std::is_arithmetic_v<Value> || std::is_enum_v<Value>) return op(state, base);
    else if constexpr (std::is_bounded_array_v<Value> || fixed_detail::arrayExtent<Value> != ~std::size_t{}) {
        unsigned i{};
        for (auto& v : state) if (!visit(v, base[i++], op)) return false;
        return true;
    } else return fixed_detail::fields(state, [&](auto&... value) {
        return fixed_detail::fields(base, [&](const auto&... prior) { return (visit(value, prior, op) && ...); });
    });
}

template<class T> struct Changes {
    static constexpr unsigned count = extent<T>();
    static_assert(count);
    std::array<unsigned char, (count + 7) / 8> mask{};

    bool write(FixedWriter& out, const T& value, const T& old) {
        unsigned i{};
        auto compare = [&](const auto& a, const auto& b) {
            if (std::memcmp(&a, &b, sizeof(a))) mask[i / 8] |= 1u << (i % 8);
            ++i;
            return true;
        };
        if (!visit(value, old, compare) || !out.tryWrite(mask)) return false;
        i = 0;
        auto emit = [&](const auto& v, const auto&) {
            const auto bit = i++;
            return !(mask[bit / 8] & (1u << (bit % 8))) || out.tryWrite(v);
        };
        return visit(value, old, emit);
    }
    bool read(FixedReader& in, T& value, const T& old) {
        if (!in.tryRead(mask)) return false;
        if constexpr (count % 8) if (mask.back() >> (count % 8)) return false;
        unsigned i{};
        value = old;
        auto apply = [&](auto& v, const auto&) {
            const auto bit = i++;
            return !(mask[bit / 8] & (1u << (bit % 8))) || in.tryRead(v);
        };
        return visit(value, old, apply);
    }
};

struct Receipt { unsigned tick{}; bool known{}; };
template<class Request> struct Commands {
    Request commands;
    Receipt received;
};
} // namespace delta

// Each frame names the complete visible set. Entry uses a full state, exit is
// implicit, and unchanged properties come only from the exact named baseline.
template<class State, class Policy>
struct DeltaPacket {
    using Settings = Policy;
    using Players = Snapshot<State, Policy::visible>;
    using Objects = Snapshot<typename Policy::WorldState, Policy::objects>;
    struct Frame {
        static constexpr auto type = "Alpha.Net.Delta.v1";
        Players players{};
        Objects world{};
    };
    static_assert(std::is_trivially_copyable_v<Frame>);

    // Ring entries are the acknowledged wire state, never a predicted or
    // interpolated pose. Session, owner and ticket prevent slot reuse.
    class Window {
        static_assert(Policy::depth);
        std::array<Frame, Policy::depth> frames_{};
        unsigned current_{Policy::depth};
    public:
        void clear() {
            current_ = Policy::depth;
            for (auto& entry : frames_) entry.players.session = 0;
        }
        const Frame* latest() const { return current_ < Policy::depth ? &frames_[current_] : nullptr; }
        void put(const Frame& frame) {
            current_ = frame.players.tick % Policy::depth;
            frames_[current_] = frame;
        }
        const Frame* get(const Players& target, unsigned tick) const {
            const auto& entry = frames_[tick % Policy::depth];
            const auto& old = entry.players;
            return target.tick - tick <= Policy::depth && newer(target.tick, tick) &&
                   old.tick == tick && old.session && old.session == target.session &&
                   old.owner == target.owner && old.ticket == target.ticket ? &entry : nullptr;
        }
    };

private:
    template<class T, unsigned Max>
    static bool write(FixedWriter& out, const Snapshot<T, Max>& values, const Snapshot<T, Max>* old) {
        if (values.count > Max || !out.tryWrite(values.count)) return false;
        for (unsigned i = 0; i < values.count; ++i) {
            const auto& entry = values.entities[i];
            if (!entry.id || !out.tryWrite(entry.id)) return false;
            const T* prior = old ? old->find(entry.id) : nullptr;
            if (prior ? !delta::Changes<T>{}.write(out, entry.state, *prior) : !out.tryWrite(entry.state))
                return false;
        }
        return true;
    }
    template<class T, unsigned Max>
    static bool read(FixedReader& in, Snapshot<T, Max>& values, const Snapshot<T, Max>* old) {
        unsigned count{};
        if (!in.tryRead(count) || count > Max) return false;
        for (unsigned i = 0; i < count; ++i) {
            unsigned id{};
            T state{};
            if (!in.tryRead(id) || !id) return false;
            const T* prior = old ? old->find(id) : nullptr;
            if (prior ? !delta::Changes<T>{}.read(in, state, *prior) : !in.tryRead(state)) return false;
            if (!values.add(id, state)) return false;
        }
        return true;
    }

public:
    // Budget for a full recovery frame even when a sparse delta would fit.
    // Otherwise losing the baseline could permanently strand a crowded peer.
    // Preserve the owner, then world objects and other players in source order.
    static bool fit(Frame& frame, unsigned mtu, unsigned& omitted) {
        constexpr auto header = FixedWriter::headerSize + sizeof(unsigned) * (Policy::objects ? 7 : 6)
                              + sizeof(std::uint64_t) + sizeof(bool);
        constexpr auto player = sizeof(unsigned) + delta::extent<State, true>();
        if (mtu < header + player || !frame.players.count ||
            frame.players.entities[0].id != frame.players.owner) return false;
        unsigned left = mtu - header - player;
        auto take = [&](unsigned& count, unsigned size, unsigned reserved) {
            const unsigned limit = reserved + left / size;
            if (count > limit) {
                omitted += count - limit;
                count = limit;
            }
            left -= (count - reserved) * size;
        };
        if constexpr (Policy::objects)
            take(frame.world.count, sizeof(unsigned) + delta::extent<typename Policy::WorldState, true>(), 0);
        take(frame.players.count, player, 1);
        return true;
    }

    static Result<unsigned> encode(const Frame& value, const Frame* base, std::span<unsigned char> bytes) {
        if (bytes.size() > ~0u) return fail("Network packet too large");
        FixedWriter out(bytes.data(), unsigned(bytes.size()), fixedSchema<Frame>());
        const auto& p = value.players;
        if (!out.tryWrite(p.session, p.tick, p.ack, p.owner, p.echo, p.ticket, bool(base)) ||
            (base && !out.tryWrite(base->players.tick)) || !write(out, p, base ? &base->players : nullptr))
            return fail("Player update too large");
        if constexpr (Policy::objects)
            if (!write(out, value.world, base ? &base->world : nullptr)) return fail("World update too large");
        return out.finish();
    }

    static Result<Frame> decode(std::span<const unsigned char> bytes, const Window& window,
                                bool& differential, bool& missing) {
        missing = differential = false;
        if (bytes.size() > ~0u) return fail("Network packet too large");
        FixedReader in(bytes.data(), unsigned(bytes.size()), fixedSchema<Frame>(), 0);
        Frame frame{};
        auto& p = frame.players;
        if (!in.tryRead(p.session, p.tick, p.ack, p.owner, p.echo, p.ticket, differential))
            return fail("Invalid update header");
        const Frame* base{};
        if (differential) {
            unsigned tick{};
            if (!in.tryRead(tick)) return fail("Invalid baseline");
            if (!(base = window.get(p, tick))) {
                const auto* latest = window.latest();
                missing = !latest || (latest->players.session == p.session && latest->players.owner == p.owner &&
                    latest->players.ticket == p.ticket && newer(p.tick, latest->players.tick));
                return fail("Expired baseline");
            }
        }
        if (!read(in, p, base ? &base->players : nullptr)) return fail("Invalid player update");
        if constexpr (Policy::objects) {
            frame.world.tick = p.tick;
            frame.world.session = p.session;
            if (!read(in, frame.world, base ? &base->world : nullptr)) return fail("Invalid world update");
        }
        if (!in.finish()) return fail("Trailing network data");
        return frame;
    }
};

namespace delta {
struct Empty { explicit Empty(unsigned = 0) {} };

// Select visible entities before encoding, including on a late join or
// resynchronization. History is bounded by visible capacity per peer.
template<class Wire, unsigned Players>
struct Sender {
    using Policy = typename Wire::Settings;
    struct Peer {
        typename Wire::Window history;
        Receipt received;
    };
    std::array<Peer, Players> peers{};
    unsigned omitted{};

    Status publish(auto& runtime, auto& game, unsigned slot, const auto& update, Metrics& metrics, auto send) {
        auto& peer = peers[slot];
        typename Wire::Frame next{};
        auto& p = next.players;
        p.session = update.session;
        p.tick = update.tick;
        p.ack = update.ack;
        p.owner = update.owner;
        p.echo = update.echo;
        p.ticket = update.ticket;
        const auto* own = update.find(p.owner);
        if (!own || !p.add(p.owner, *own)) return fail("Missing owner");
        for (unsigned i = 0; i < update.count && p.count < Policy::visible; ++i) {
            const auto& entity = update.entities[i];
            if (entity.id == p.owner) continue;
            if constexpr (requires { game.relevant(*own, entity); })
                if (!game.relevant(*own, entity)) continue;
            if (!p.add(entity.id, entity.state)) return fail("Invalid visible player");
        }
        if constexpr (Policy::objects) {
            next.world.session = p.session;
            next.world.tick = p.tick;
            if (auto s = game.world(runtime, *own, next.world); !s) return s;
            if (next.world.count > Policy::objects) return fail("Invalid world count");
        }
        auto* base = peer.received.known ? peer.history.get(p, peer.received.tick) : nullptr;
        auto encode = [&](auto bytes) -> Result<unsigned> {
            if (!Wire::fit(next, bytes.size(), omitted)) return fail("Network owner exceeds MTU");
            if (base) {
                if (auto size = Wire::encode(next, base, bytes)) return size;
                base = nullptr; // A dense delta may exceed the transport MTU.
            }
            return Wire::encode(next, nullptr, bytes);
        };
        if (auto s = send(encode); !s) return s;
        metrics.worldObjects += next.world.count;
        peer.history.put(next);
        if (base) ++metrics.deltaUpdates;
        else {
            ++metrics.fullUpdates;
            if (peer.received.known) ++metrics.resyncs;
        }
        return {};
    }
};

template<class Wire, class Policy>
struct Receiver {
    using WorldState = typename Policy::WorldState;
    typename Wire::Window history;
    Replicas<WorldState, Policy::objects> objects;
    bool differential{}, resync{};
    explicit Receiver(unsigned session) : objects(session) {}

    auto decode(std::span<const unsigned char> bytes, Metrics& metrics) {
        bool missing{};
        auto result = Wire::decode(bytes, history, differential, missing);
        if (missing && !resync) {
            resync = true;
            ++metrics.resyncs;
        }
        return result;
    }

    void remember(const typename Wire::Frame& message, Metrics& metrics) {
        history.put(message);
        resync = false;
        if (differential) ++metrics.deltaUpdates;
        else ++metrics.fullUpdates;
    }

    // The caller validates both sets before any spawn or component write.
    template<class Pool>
    Status apply(auto& runtime, auto& game, Pool& replicas, const typename Wire::Frame& message) {
        const auto& frame = message.players;
        const auto& world = message.world;
        auto spawn = [&](auto& r, unsigned id) { return game.spawn(r, id); };
        auto ready = [](auto& obj, const auto& state) {
            return Projection<std::remove_cvref_t<decltype(state)>>::ready(obj, state);
        };
        auto checked = [](const auto&) { return true; };
        using Fields = Projection<WorldState>;
        auto spawnObject = [&](auto& r, unsigned id) { return game.spawnWorld(r, id, *world.find(id)); };
        auto stage = [&]() -> Status {
            typename Pool::Plan players;
            typename decltype(objects)::Plan staged;
            if (auto s = replicas.prepare(runtime, frame, players, checked, spawn, ready); !s) return s;
            if (auto s = objects.prepare(runtime, world, staged, checked, spawnObject, ready); !s) return s;
            if (auto s = replicas.commit(runtime, frame, players); !s) return s;
            return objects.commit(runtime, world, staged);
        };
        if (auto s = runtime.withObjectRollback(stage); !s) return s;
        for (unsigned i = 0; i < world.count; ++i) {
            const auto& e = world.entities[i];
            if (auto s = Fields::apply(*objects.find(runtime, e.id), e.state); !s) return s;
        }
        return {};
    }
};
} // namespace delta

} // namespace Alpha::Engine::Net
