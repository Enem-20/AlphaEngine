#pragma once
#include <Alpha/Engine/Replication.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>
#include <Alpha/Engine/NetworkPackets.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/NetworkTraffic.hpp>
#endif

namespace Alpha::Engine::Net {

// Opt in with "using Replication = Net::Delta<...>" on both rule sets.
// Visible includes the owner. Objects have an independent, stable ID space.
template<unsigned Visible, class Object = unsigned, unsigned Objects = 0, unsigned Depth = 8, unsigned Parts = 1>
struct Delta {
    static_assert(Visible > 0 && Parts >= 1 && Parts <= 32);
    using WorldState = Object;
    static constexpr unsigned visible = Visible, objects = Objects, depth = Depth, parts = Parts;
};

class Traffic;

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

// Interpolation is a presentation operation. Never write interpolated values
// back into a baseline. Discrete fields switch at the next authoritative tick.
template<class T> T interpolate(auto& game, const T& a, const T& b, float alpha) {
    if (alpha <= 0) return a;
    if (alpha >= 1) return b;
    if constexpr (requires { game.blend(a, b, alpha); }) return game.blend(a, b, alpha);
    else {
        auto value = a;
        auto blend = [&](auto& field, const auto& next) {
            if constexpr (std::is_floating_point_v<std::remove_cvref_t<decltype(field)>>)
                field = field * (1 - alpha) + next * alpha;
            return true;
        };
        visit(value, b, blend);
        return value;
    }
}

template<class Frame> struct Interval {
    const Frame* before{};
    const Frame* after{};
    unsigned tick;
    float fraction;

    void include(const Frame& frame) {
        if (!newer(frame.tick, tick)) {
            if (!before || newer(frame.tick, before->tick)) before = &frame;
        } else if (!after || newer(after->tick, frame.tick)) after = &frame;
    }
    auto sample(const typename Frame::Entity& current, auto blend) const {
        const auto* a = before ? before->find(current.id) : nullptr;
        const auto* b = after ? after->find(current.id) : nullptr;
        if (!a) return b ? *b : current.state;
        if (!b || (before->tick == tick && !fraction)) return *a;
        const float t = (float(tick - before->tick) + fraction) / float(after->tick - before->tick);
        return blend(*a, *b, t);
    }
};

#if !ALPHA_PS1
// Count only the field values carried on the wire. Entry IDs, change masks,
// acknowledgments and packet headers are already in the session totals.
template<class T> void account(Traffic& traffic, bool sending, const T& state, const T* base) {
    if constexpr (requires { typename T::Component; }) {
        using C = typename T::Component;
        unsigned size{};
        if (!base) size = extent<T, true>();
        else {
            auto measure = [&](const auto& a, const auto& b) {
                if (std::memcmp(&a, &b, sizeof(a))) size += sizeof(a);
                return true;
            };
            visit(state, *base, measure);
        }
        constexpr auto name = [] {
#if ALPHA_HAS_STATIC_REFLECTION
            constexpr auto type = std::meta::dealias(^^C);
            if constexpr (std::meta::has_identifier(type)) return std::define_static_string(std::meta::identifier_of(type));
            else
#endif
            if constexpr (requires { std::string_view{C::type}; }) return C::type;
            else return "Component";
        }();
        traffic.add(fixed_detail::name<C>(), name, sending ? size : 0, sending ? 0 : size);
    } else if constexpr (std::is_class_v<T>) {
        fixed_detail::fields(state, [&](const auto&... fields) {
            fixed_detail::fields(base ? *base : state, [&](const auto&... prior) {
                (account(traffic, sending, fields, base ? &prior : nullptr), ...);
            });
        });
    }
}
#endif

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
    static constexpr unsigned header = FixedWriter::headerSize + sizeof(unsigned) * (Policy::objects ? 7 : 6)
                                    + sizeof(std::uint64_t) + sizeof(bool);
    static constexpr unsigned playerSize = sizeof(unsigned) + delta::extent<State, true>();
    static constexpr unsigned worldSize = sizeof(unsigned) + delta::extent<typename Policy::WorldState, true>();
    static constexpr unsigned maxSize = header + Policy::visible * playerSize + Policy::objects * worldSize;

    template<class Group>
    static void accountGroup(Traffic* traffic, bool sending, const Group& values, const Group* old = nullptr) {
#if !ALPHA_PS1
        if (!traffic) return;
        for (unsigned i = 0; i < values.count; ++i) {
            const auto& entry = values.entities[i];
            delta::account(*traffic, sending, entry.state, old ? old->find(entry.id) : nullptr);
        }
#endif
    }
    static void account(Traffic* traffic, bool sending, const Frame& frame, const Frame* base) {
        accountGroup(traffic, sending, frame.players, base ? &base->players : nullptr);
        if constexpr (Policy::objects) accountGroup(traffic, sending, frame.world, base ? &base->world : nullptr);
    }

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
        auto interval(unsigned tick, float fraction) const {
            delta::Interval<Objects> bounds{.tick = tick, .fraction = fraction};
            for (const auto& frame : frames_)
                if (frame.players.session) bounds.include(frame.world);
            return bounds;
        }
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
    // Preserve the owner, then merge ranked lists until the budget is full.
    template<class Prefer = decltype([](const auto&, const auto&) { return true; })>
    static bool fit(Frame& frame, unsigned mtu, unsigned& omitted, Prefer preferWorld = {}) {
        if (mtu < header + playerSize || !frame.players.count || frame.players.count > Policy::visible ||
            frame.world.count > Policy::objects ||
            frame.players.entities[0].id != frame.players.owner) return false;
        if (mtu >= maxSize) return true;
        unsigned left = mtu - header - playerSize, players = 1, objects = 0;
        for (;;) {
            const bool player = players < frame.players.count && playerSize <= left;
            const bool world = objects < frame.world.count && worldSize <= left;
            if (!player && !world) break;
            if (world && (!player || preferWorld(frame.world.entities[objects], frame.players.entities[players]))) {
                ++objects;
                left -= worldSize;
            } else {
                ++players;
                left -= playerSize;
            }
        }
        omitted += frame.players.count - players + frame.world.count - objects;
        frame.players.count = players;
        frame.world.count = objects;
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
                                bool& differential, bool& missing, unsigned* baseline = nullptr) {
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
            if (baseline) *baseline = tick;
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

    Status publish(auto& runtime, auto& game, unsigned slot, const auto& update, Metrics& metrics, auto send,
                   Traffic* traffic = nullptr) {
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
        auto rank = [&](const auto& entity) {
            if constexpr (requires { game.priority(*own, entity); }) return game.priority(*own, entity);
            else return 0;
        };
        for (unsigned i = 0; i < update.count; ++i) {
            const auto& entity = update.entities[i];
            if (entity.id == p.owner) continue;
            if constexpr (requires { game.relevant(*own, entity); })
                if (!game.relevant(*own, entity)) continue;
            if (p.count == Policy::visible) ++omitted;
            if (!p.select(entity.id, entity.state, rank, 1)) return fail("Invalid visible player");
        }
        if constexpr (Policy::objects) {
            next.world.session = p.session;
            next.world.tick = p.tick;
            if (auto s = game.world(runtime, *own, next.world); !s) return s;
            if (next.world.count > Policy::objects) return fail("Invalid world count");
            auto& entries = next.world.entities;
            if constexpr (requires { game.priority(*own, entries[0]); }) {
                for (unsigned i = 1; i < next.world.count; ++i) {
                    auto value = entries[i];
                    unsigned j = i;
                    while (j && rank(entries[j - 1]) < rank(value)) {
                        entries[j] = entries[j - 1];
                        --j;
                    }
                    entries[j] = value;
                }
            }
        }
        auto* base = peer.received.known ? peer.history.get(p, peer.received.tick) : nullptr;
        auto encode = [&](auto bytes) -> Result<unsigned> {
            auto prefer = [&](const auto& object, const auto& player) { return rank(object) >= rank(player); };
            if (!Wire::fit(next, bytes.size(), omitted, prefer)) return fail("Network owner exceeds budget");
            if (base) {
                if (auto size = Wire::encode(next, base, bytes)) return size;
                base = nullptr; // A dense delta may exceed the transport MTU.
            }
            return Wire::encode(next, nullptr, bytes);
        };
        if (auto s = send(encode); !s) return s;
        Wire::account(traffic, true, next, base);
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
    [[no_unique_address]] std::conditional_t<(Policy::parts > 1),
        transport::Assembly<Wire::maxSize, Policy::parts>, Empty> assembly;
    bool differential{}, resync{};
    unsigned baseline{};
    explicit Receiver(unsigned session) : objects(session) {}

    auto decode(std::span<const unsigned char> bytes, Metrics& metrics) {
        bool missing{};
        auto result = Wire::decode(bytes, history, differential, missing, &baseline);
        if (missing && !resync) {
            resync = true;
            ++metrics.resyncs;
        }
        return result;
    }

    void remember(const typename Wire::Frame& message, Metrics& metrics, Traffic* traffic = nullptr) {
        Wire::account(traffic, false, message, differential ? history.get(message.players, baseline) : nullptr);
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
        auto spawnObject = [&](auto& r, unsigned id) { return game.spawnWorld(r, id, *world.find(id)); };
        auto stage = [&]() -> Status {
            typename Pool::Plan players;
            typename decltype(objects)::Plan staged;
            if (auto s = replicas.prepare(runtime, frame, players, checked, spawn, ready); !s) return s;
            if (auto s = objects.prepare(runtime, world, staged, checked, spawnObject, ready); !s) return s;
            if (auto s = replicas.commit(runtime, frame, players); !s) return s;
            return objects.commit(runtime, world, staged);
        };
        return runtime.withObjectRollback(stage);
    }
};
} // namespace delta

} // namespace Alpha::Engine::Net
