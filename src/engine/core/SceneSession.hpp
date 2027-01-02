#pragma once
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/NetworkComponents.hpp>
#include <Alpha/Engine/NetworkSession.hpp>
#include <Alpha/Engine/ScenePrediction.hpp>
#include <Alpha/Engine/SceneSecurity.hpp>
#include <bit>
#include <concepts>
#include <memory>
#include <random>

namespace Alpha::Engine::Net {
namespace scene_wire {
using transport::Bytes;
using Buffer = std::span<unsigned char>;

inline constexpr unsigned capacity = NetworkSession::maxBytes, clients = 8, timeoutMs = 5000;
inline constexpr unsigned limit = FixedWriter::headerSize + 40 + capacity;
inline constexpr unsigned parts = 32;
using scene_security::Identity;
using scene_security::Protection;
static_assert(limit <= (Protection::mtu - transport::Piece::header) * parts);

struct Request {
    static constexpr auto type = "Alpha.Net.SceneRequest.v1";
    std::uint64_t schema{}, ticket{};
    unsigned session{}, sequence{}, size{}, ack{}, stamp{};
};
struct InputRequest {
    static constexpr auto type = "Alpha.Net.SceneInput.v2";
    Request request;
    unsigned first{}, count{}, actors{};

    // Variable length lanes only include the commands still pending.
    // The wire never contains containers, pointers or C++ padding.
    static constexpr unsigned header = FixedWriter::headerSize + 36 + 12;
    static Result<unsigned> encode(const Request& r, const SceneInputs& inputs, Buffer bytes) {
        FixedWriter writer(bytes.data(), unsigned(bytes.size()), fixedSchema<InputRequest>());
        const InputRequest data{r, inputs.first, inputs.count, unsigned(inputs.actors.size())};
        if (!writer.tryWrite(data)) return fail("Invalid prediction request");
        for (const auto& lane : inputs.actors) {
            if (lane.count > SceneCommands::capacity || !writer.tryWrite(lane.networkId, std::uint8_t(lane.count)))
                return fail("Invalid prediction actor");
            for (unsigned i = 0; i < lane.count; ++i)
                if (!writer.tryWrite(lane.inputs[i])) return fail("Invalid prediction input");
        }
        return writer.finish();
    }
    static Result<Request> decode(Bytes bytes, SceneInputs& inputs) {
        FixedReader reader(bytes.data(), unsigned(bytes.size()), fixedSchema<InputRequest>(), 0);
        InputRequest data;
        if (!reader.tryRead(data) || data.count > SceneCommands::capacity ||
            data.actors > SceneInputs::maxActors || data.actors > reader.remaining() / 8 ||
            (!data.count && data.actors)) return fail("Invalid prediction request");
        inputs.first = data.first;
        inputs.count = data.count;
        inputs.actors.resize(data.actors);
        for (auto& lane : inputs.actors) {
            std::uint8_t count{};
            if (!reader.tryRead(lane.networkId, count) || !count || count > data.count)
                return fail("Invalid prediction lane");
            lane.count = count;
            lane.first = data.first + data.count - count;
            for (unsigned i = 0; i < count; ++i)
                if (!reader.tryRead(lane.inputs[i])) return fail("Invalid prediction input");
        }
        if (!reader.finish()) return fail("Invalid prediction size");
        return data.request;
    }
};
struct Snapshot {
    static constexpr auto type = "Alpha.Net.SceneSnapshot.v1";
    std::uint64_t schema{}, ticket{};
    unsigned session{}, tick{}, base{}, echo{};
};

constexpr unsigned next(unsigned n) { return n == ~0u ? 1 : n + 1; }

template<class T>
concept Applied = std::same_as<T, Status> || std::same_as<T, Result<bool>>;

// A ring shared by all peers on the server. Zero is reserved for "no
// baseline". Rotate a staging buffer into the ring only after validation
// and commit. A rejected frame cannot damage a live baseline on wraparound.
class History {
    static constexpr unsigned depth = 16;
    std::array<unsigned, depth> ticks_{}, indices_{};
    std::vector<unsigned char> storage_;
    unsigned size_, pending_{depth};
    Buffer slot(unsigned index) { return {storage_.data() + index * size_, size_}; }
public:
    explicit History(unsigned size) : storage_((depth + 1) * size), size_(size) {
        for (unsigned i = 0; i < depth; ++i) indices_[i] = i;
    }
    void clear() { ticks_.fill(0); }
    Bytes find(unsigned tick) {
        if (tick && ticks_[tick % depth] == tick) return slot(indices_[tick % depth]);
        return {};
    }
    Buffer begin() { return slot(pending_); }
    void commit(unsigned tick) {
        ticks_[tick % depth] = tick;
        std::swap(indices_[tick % depth], pending_);
    }
};

// Compare the canonical field stream, never C++ record padding. A sparse
// patch uses one bit per block and sends just the marked blocks. Identical
// snapshots need an echo only. Dense patches fall back to a full frame.
class Patch {
    static constexpr unsigned block = 16;
    static constexpr unsigned length(unsigned size) { return (size + block * 8 - 1) / (block * 8); }
    static constexpr unsigned chunk(unsigned left) { return left < block ? left : block; }
    static constexpr unsigned bit(unsigned i) { return 1u << (i % 8); }
    // A sparse delta may change only one block in a 32 KiB frame. Walk
    // its set bits in wire order instead of testing every block twice.
    static bool changed(Bytes mask, unsigned size, auto visit) {
        for (unsigned i = 0; i < mask.size(); ++i) {
            for (unsigned bits = mask[i]; bits; bits &= bits - 1) {
                const unsigned pos = (8 * i + std::countr_zero(bits)) * block;
                if (!visit(pos, chunk(size - pos))) return false;
            }
        }
        return true;
    }
public:
    static Result<unsigned> encode(Snapshot& header, Bytes current, Bytes base, Buffer buffer,
                                   unsigned player = 0, unsigned ack = 0) {
        if (current.size() > capacity || (header.base && (base.empty() || base.size() != current.size())))
            return fail("Invalid scene baseline");
        unsigned char mask[length(capacity)];
        const unsigned size = unsigned(current.size());
        unsigned maskSize{};
        if (header.base && std::memcmp(current.data(), base.data(), size)) {
            unsigned cost = maskSize = length(size);
            std::memset(mask, 0, maskSize);
            auto compare = [&](unsigned pos, unsigned n) {
                if (std::memcmp(current.data() + pos, base.data() + pos, n)) {
                    const unsigned i = pos / block;
                    mask[i / 8] |= bit(i);
                    cost += n;
                    if (cost >= size) header.base = 0;
                }
            };
            // Keep the common comparison fixed-size so it can be inlined.
            // Only the last partial block needs a variable length.
            unsigned pos = 0;
            for (; pos + block <= size && header.base; pos += block) compare(pos, block);
            if (pos < size && header.base) compare(pos, size - pos);
        }
        FixedWriter out(buffer.data(), unsigned(buffer.size()), fixedSchema<Snapshot>());
        if (!out.tryWrite(header)) return fail("Invalid scene header");
        if (player && (!out.tryWrite(player) || !out.tryWrite(ack))) return fail("Invalid prediction header");
        if (!header.base) {
            if (!out.writeBytes(current.data(), size)) return fail("Scene snapshot exceeds budget");
        } else if (maskSize) {
            if (!out.writeBytes(mask, maskSize)) return fail("Scene patch exceeds budget");
            if (!changed({mask, maskSize}, size, [&](unsigned pos, unsigned n) {
                    return out.writeBytes(current.data() + pos, n);
                })) return fail("Scene patch exceeds budget");
        }
        return out.finish();
    }

    static bool apply(Buffer dst, Bytes base, Bytes patch) {
        if (dst.size() > capacity || (!base.empty() && dst.size() != base.size())) return false;
        const unsigned size = unsigned(dst.size());
        if (base.empty()) {
            if (patch.size() != size) return false;
            if (size) std::memcpy(dst.data(), patch.data(), size);
            return true;
        }
        std::memcpy(dst.data(), base.data(), size);
        if (patch.empty()) return true;
        const unsigned offset = length(size);
        const unsigned bits = ((size + block - 1) / block) % 8;
        if (patch.size() <= offset || patch.size() >= size || (bits && (patch[offset - 1] >> bits))) return false;
        auto payload = patch.subspan(offset);
        return changed(patch.first(offset), size, [&](unsigned pos, unsigned n) {
            if (payload.size() < n) return false;
            std::memcpy(dst.data() + pos, payload.data(), n);
            payload = payload.subspan(n);
            return true;
        }) && payload.empty();
    }
};

struct Channel {
    std::shared_ptr<Datagram> socket;
    std::unique_ptr<Protection> protection;
    transport::Link link;
    Metrics metrics;
    std::uint64_t schema;
    Endpoint server;
    unsigned size, rate;
    History history;
    unsigned previous{}, credit{1000};
    Channel(std::uint64_t schema, Endpoint server, unsigned size, unsigned rate)
        : schema(schema), server(server), size(size), rate(rate), history(size) {}

    Status dispatch(Endpoint to, const Identity& client, Bytes bytes) {
        if (!protection) return transport::dispatch(link, *socket, to, metrics, bytes);
        unsigned char sealed[Datagram::mtu];
        auto length = protection->seal(client, bytes, sealed);
        if (!length) return fail(length.error());
        return transport::dispatch(link, *socket, to, metrics, {sealed, *length});
    }
    template<class T> Status send(Endpoint to, const Identity& client, const T& packet) {
        unsigned char buffer[Datagram::mtu];
        auto size = Packet<T>::encode(packet, buffer);
        if (!size) return fail(size.error());
        return dispatch(to, client, {buffer, *size});
    }
    auto authenticate(Protection::Incoming& incoming) {
        return [this, &incoming](Buffer& packet) {
            return !protection || protection->open(packet, incoming);
        };
    }

    // Preserve the fractional period across render frames, skip catch-up
    // bursts after a pause, and allow the millisecond clock to wrap.
    bool due(unsigned now) {
        const auto elapsed = now - std::exchange(previous, now);
        if (credit < 1000) credit += std::min(elapsed, 1000u) * rate;
        if (credit < 1000) return false;
        credit %= 1000;
        return true;
    }
};

struct Server {
    struct Offer {
        Endpoint from{};
        transport::Challenge challenge{};
        unsigned time{};
        Identity identity{};
    };
    struct Peer {
        Endpoint from{};
        Request request{};
        unsigned time{};
        bool pending{};
        unsigned player{}, ack{};
        Identity identity{};
        scene_security::Window received{};
        std::unique_ptr<transport::Assembly<capacity, parts>> inputs{};
    };
    std::array<Offer, clients * 2> offers{};
    std::array<Peer, clients> peers{};
    SceneInputs commands;
    unsigned cursor{}, tick{};
#if ALPHA_PLAY_MODULE
    bool host{};
#endif

    Status accept(Channel& c, Endpoint from, const Request& r, unsigned now,
                  const Protection::Incoming& incoming, ScenePrediction* prediction, const SceneInputs& commands) {
        auto reject = [&]() -> Status { ++c.metrics.rejected; return {}; };
        if (!from.port || !from.address || (from.address >> 24) >= 224 ||
            (!c.protection && (from.address >> 24) != 127) || r.schema != c.schema ||
            r.size != c.size || !r.session || !r.sequence) return reject();

        const auto identity = incoming.identity;
#if ALPHA_PLAY_MODULE
        if (host && identity.player == 1) return reject();
#endif
        Peer* vacant{};
        for (auto& p : peers) {
#if ALPHA_PLAY_MODULE
            if (host && &p == peers.data()) continue;
#endif
            if (!p.from.port && !vacant) vacant = &p;
            if (p.from.port && identity.player && p.player == identity.player && p.from != from) return reject();
            if (p.from != from) continue;
            if (p.identity.player != identity.player) return reject();
            if (r.session != p.request.session || p.identity != identity) { vacant = &p; break; }
            if (r.ticket != p.request.ticket) return reject();
            if (!newer(r.sequence, p.request.sequence)) { ++c.metrics.stale; return {}; }
            // A zero number here denotes a fully assembled request. Every
            // authenticated fragment has already passed this peer's window.
            if (c.protection && incoming.number && !p.received.admit(incoming.number)) return reject();
            if (prediction && !prediction->accept(p.player, commands)) return reject();
            p.request = r;
            p.time = now;
            p.pending = true;
            return {};
        }
        // Return reachability, not authentication. Pending offers have a
        // separate bounded window and never displace a connected client.
        Offer* offer{};
        for (auto& candidate : offers)
            if (candidate.from == from && candidate.challenge.session == r.session &&
                candidate.identity == identity && now - candidate.time < timeoutMs)
                offer = &candidate;
        if (!r.ticket) {
            if (r.ack || !vacant) return reject();
            if (!offer) {
                std::uint64_t ticket{};
                if (c.protection) ticket = c.protection->ticket();
                else {
                    std::random_device random;
                    ticket = (std::uint64_t(random()) << 32) | random();
                }
                if (!ticket) return reject();
                offer = &offers[cursor++ % offers.size()];
                *offer = {from, {r.session, ticket}, now, identity};
            }
            return c.send(from, identity, offer->challenge);
        }
        if (!offer || r.ticket != offer->challenge.ticket || r.ack || !vacant || commands.count) return reject();
        const auto player = identity.player ? identity.player : unsigned(vacant - peers.data()) + 1;
        if (vacant->from.port) ++c.metrics.reconnects;
        if (prediction) prediction->reset(player);
        *vacant = {from, r, now, true, player, 0, identity};
        if (c.protection) vacant->received.admit(incoming.number);
        *offer = {};
        return {};
    }

    Status publish(Channel& c, Peer& peer, Bytes current, bool predicted) {
        auto& r = peer.request;
        Bytes base = c.history.find(r.ack);
        Snapshot header{c.schema, r.ticket, r.session, tick, base.empty() ? 0 : r.ack, r.stamp};
        auto encode = [&](Buffer bytes) {
            return Patch::encode(header, current, base, bytes, predicted ? peer.player : 0, peer.ack);
        };
        auto send = [&](Bytes bytes) { return c.dispatch(peer.from, peer.identity, bytes); };
        auto split = [&]<unsigned mtu>() {
            // Keep the 32 KiB fragmentation buffer off the common send path.
            if (current.size() + FixedWriter::headerSize + (predicted ? 40 : 32) <= mtu) {
                unsigned char packet[mtu];
                auto length = encode(packet);
                if (!length) return Status(fail(length.error()));
                return send(Bytes{packet, *length});
            }
            return transport::split<mtu, limit, parts>(r.session, tick, r.ticket, c.metrics, encode, send);
        };
        auto result = c.protection ? split.template operator()<Protection::mtu>() :
                                    split.template operator()<Datagram::mtu>();
        if (!result) return result;
        if (header.base) ++c.metrics.deltaUpdates;
        else ++c.metrics.fullUpdates;
        if (r.ack && base.empty() && c.size) ++c.metrics.resyncs;
        peer.pending = false;
        return {};
    }

    template<class Runtime> Status advance(Channel& c, auto& capture, unsigned now,
                                            Runtime* runtime, ScenePrediction* prediction) {
        for (auto& p : peers) if (p.from.port && now - p.time >= timeoutMs) {
            if (prediction) prediction->reset(p.player);
            p = {};
        }
        Protection::Incoming incoming;
        auto receive = [&](Endpoint from, const Request& r) {
            return accept(c, from, r, now, incoming, prediction, commands);
        };
        auto decode = [&](Bytes bytes) -> Result<Request> {
            if (!prediction) return Packet<Request>::decode(bytes);
            return InputRequest::decode(bytes, commands);
        };
        auto filter = [&](Endpoint from, Bytes& bytes) -> Status {
            if (!prediction || !transport::tagged<transport::Piece>(bytes)) return {};
            // Allocate reassembly only for an established peer after the
            // address/ticket handshake and (if enabled) authentication.
            for (auto& peer : peers) {
                if (!peer.from.port || peer.from != from || peer.identity != incoming.identity) continue;
                if (c.protection && !peer.received.admit(incoming.number)) break;
                incoming.number = 0;
                if (!peer.inputs) peer.inputs = std::make_unique<transport::Assembly<capacity, parts>>();
                const auto& r = peer.request;
                bytes = c.protection ? peer.inputs->accept<Protection::mtu>(bytes, r.session, r.ticket, c.metrics) :
                                       peer.inputs->accept<Datagram::mtu>(bytes, r.session, r.ticket, c.metrics);
                return {};
            }
            ++c.metrics.rejected;
            bytes = {};
            return {};
        };
        if (auto s = transport::drain<Request>(*c.socket, c.metrics, receive, {}, decode, filter,
                                               c.authenticate(incoming)); !s)
            return s;
        c.metrics.peers = 0;
        bool pending{};
        for (auto& p : peers) {
            if (p.from.port) ++c.metrics.peers;
            pending |= p.pending;
        }
        if (!c.due(now)) return {};
        if constexpr (!std::is_void_v<Runtime>) {
#if ALPHA_PLAY_MODULE
            if (host && prediction)
                if (auto s = prediction->stepHost(*runtime, c.rate); !s) return s;
#endif
            if (prediction)
                for (auto& p : peers) if (p.from.port)
                    if (auto s = prediction->step(*runtime, p.player, c.rate, p.ack); !s) return s;
        }
        if (!pending) return {};
        auto state = c.history.begin();
        if (auto s = capture(state); !s) return s;
        tick = next(tick);
        c.history.commit(tick);
        for (auto& p : peers) if (p.pending)
            if (auto s = publish(c, p, state, prediction != nullptr); !s) return s;
        return {};
    }
};

struct Client {
    using Assembly = transport::Assembly<limit, parts>;
    std::unique_ptr<Assembly> assembly;
    SceneInputs commands;
    unsigned session{}, sequence{}, latest{}, seen{}, player{};
    std::uint64_t ticket{};
    bool resync{};
    explicit Client(unsigned size, bool secure = false) {
        if (size + FixedWriter::headerSize + 40 > (secure ? Protection::mtu : Datagram::mtu))
            assembly = std::make_unique<Assembly>();
    }

    void connect(Channel& c, unsigned now) {
        if (session) ++c.metrics.reconnects;
        if (c.protection) {
            c.protection->refresh();
            session = unsigned(c.protection->ticket());
        } else session = std::random_device{}();
        if (!session) session = 1;
        ticket = sequence = latest = player = c.metrics.pending = 0;
        resync = false;
        seen = now;
        c.metrics.peers = c.metrics.rttSamples = 0;
        c.metrics.rttMs = 0;
        c.history.clear();
        if (assembly) assembly->clear();
        c.link.reset();
    }

    template<class Runtime = void> Status accept(Channel& c, Bytes bytes, auto& apply, unsigned now,
                                                 Runtime* runtime = nullptr, ScenePrediction* prediction = nullptr) {
        auto reject = [&]() -> Status { ++c.metrics.rejected; return {}; };
        if (transport::tagged<transport::Challenge>(bytes)) {
            auto reply = Packet<transport::Challenge>::decode(bytes);
            if (!reply || reply->session != session || !reply->ticket || ticket) return reject();
            ticket = reply->ticket;
            seen = now;
            return {};
        }
        if (!ticket) return reject();
        if (assembly)
            bytes = c.protection ? assembly->accept<Protection::mtu>(bytes, session, ticket, c.metrics) :
                                   assembly->accept<Datagram::mtu>(bytes, session, ticket, c.metrics);
        if (bytes.empty()) return {};
        FixedReader in(bytes.data(), unsigned(bytes.size()), fixedSchema<Snapshot>(), 0);
        Snapshot header;
        if (!in.tryRead(header) || header.session != session || header.ticket != ticket ||
            header.schema != c.schema || !header.tick) return reject();
        if (latest && !newer(header.tick, latest)) { ++c.metrics.stale; return {}; }
        unsigned owner{}, ack{};
        if (prediction && (!in.tryRead(owner) || !in.tryRead(ack) ||
                           (c.protection && owner != c.protection->local().player) ||
                           !prediction->accepts(owner, ack))) return reject();

        Bytes base = c.history.find(header.base);
        if (header.base && base.empty()) {
            if (!resync) ++c.metrics.resyncs;
            resync = true;
            return reject();
        }
        auto slot = c.history.begin();
        if (!Patch::apply(slot, base, bytes.last(in.remaining()))) return reject();
        auto result = apply(Bytes{slot});
        if (!result) return fail(std::move(result.error()));
        if constexpr (std::same_as<decltype(result), Result<bool>>)
            if (!*result) return reject();
        if constexpr (!std::is_void_v<Runtime>) {
            if (prediction) {
                if (auto s = prediction->reconcile(*runtime, owner, ack, c.rate, c.metrics); !s) return s;
                player = owner;
            }
        }
        c.history.commit(header.tick);
        if (latest) c.metrics.gaps += header.tick - latest - 1;
        latest = header.tick;
        seen = now;
        resync = false;
        if (header.base) ++c.metrics.deltaUpdates;
        else ++c.metrics.fullUpdates;
        c.metrics.peers = 1;
        c.metrics.rttMs = float(now - header.echo);
        ++c.metrics.rttSamples;
        return {};
    }

    template<class Runtime> Status advance(Channel& c, auto& apply, unsigned now, Runtime* runtime,
                                            ScenePrediction* prediction) {
        if (!session || now - seen >= timeoutMs) {
            connect(c, now);
            if (prediction) prediction->reset(0);
        }
        auto incoming = [&](Endpoint, Bytes bytes) { return accept(c, bytes, apply, now, runtime, prediction); };
        // A snapshot can span multiple datagrams. Decode after assembly.
        auto raw = [](Bytes bytes) -> Result<Bytes> { return bytes; };
        Protection::Incoming authenticated;
        if (auto s = transport::drain<Snapshot>(*c.socket, c.metrics, incoming, c.server, raw, {},
                                                c.authenticate(authenticated)); !s) return s;
        if (!c.due(now)) return {};
        sequence = next(sequence);
        Request request{c.schema, ticket, session, sequence, c.size, resync ? 0 : latest, now};
        auto client = c.protection ? c.protection->local() : Identity{};
        if constexpr (!std::is_void_v<Runtime>) {
            if (prediction) {
                if (auto s = prediction->predict(*runtime, player, c.rate, commands, c.metrics); !s) return s;
                auto encode = [&](Buffer bytes) { return InputRequest::encode(request, commands, bytes); };
                auto send = [&](Bytes bytes) { return c.dispatch(c.server, client, bytes); };
                auto split = [&]<unsigned mtu>() -> Status {
                    if (InputRequest::header + commands.actors.size() * (5 + 3 * commands.count) <= mtu) {
                        unsigned char packet[mtu];
                        auto length = encode(packet);
                        if (!length) return fail(length.error());
                        return send(Bytes{packet, *length});
                    }
                    return transport::split<mtu, capacity, parts>(session, sequence, ticket, c.metrics, encode, send);
                };
                return c.protection ? split.template operator()<Protection::mtu>() :
                                      split.template operator()<Datagram::mtu>();
            }
        }
        return c.send(c.server, client, request);
    }
};
} // namespace scene_wire

// Owns no socket, buffers or clock before activation. Both callbacks use the
// application's fixed schema. They must finish synchronously and may not
// retain the spans. Return false from a Result<bool> to reject malformed
// field values without failing the game loop. Errors signal local failures.
class SceneSession {
    struct State {
        scene_wire::Channel channel;
        std::unique_ptr<scene_wire::Server> server;
        std::unique_ptr<scene_wire::Client> client;
    };
    std::unique_ptr<State> state_;
public:
    static constexpr unsigned maxBytes = scene_wire::capacity, maxClients = scene_wire::clients;
    bool active() const { return bool(state_); }
    bool secure() const { return state_ && state_->channel.protection; }
#if ALPHA_PLAY_MODULE
    bool hosting() const { return state_ && state_->server && state_->server->host; }
    [[nodiscard]] Status reserveHost() {
        if (!state_ || !state_->server) return fail("Host input requires a server session");
        if (state_->channel.metrics.peers) return fail("Reserve the host before accepting peers");
        state_->server->host = true;
        return {};
    }
#endif
    unsigned player() const { return state_ && state_->client ? state_->client->player : 0; }
    void close() { state_.reset(); }
    const Metrics& metrics() const {
        static constexpr Metrics inactive{};
        return state_ ? state_->channel.metrics : inactive;
    }
    [[nodiscard]] Result<Endpoint> local() const {
        if (!state_) return fail("Inactive scene session");
        return state_->channel.socket->local();
    }

    // The staged session may borrow an existing bind until the scene swap.
    // Tick only the committed session, never two readers of the same socket.
    [[nodiscard]] Status open(const NetworkSession& settings, std::uint64_t schema, unsigned bytes,
                              const SceneSession* previous = nullptr, const SceneCredentials* credentials = nullptr) {
        if (!settings.valid()) return fail("Invalid scene network settings");
        if (!settings.role) { close(); return {}; }
        if (bytes > maxBytes) return fail("Scene replication exceeds the snapshot budget");
        Endpoint endpoint{settings.ipv4(), std::uint16_t(settings.port)};
        if (!settings.secure && (endpoint.address >> 24) != 127)
            return fail("Non-loopback networking requires NetworkSession.secure and a pre-shared key");
        auto next = std::make_unique<State>(scene_wire::Channel{schema, endpoint, bytes, settings.tickRate});
        const auto* old = previous ? previous->state_.get() : state_.get();
        const bool server = settings.role == 1;
        if (settings.secure) {
            auto& protection = next->channel.protection;
            protection = std::make_unique<scene_security::Protection>();
            if (auto s = protection->start(server ? 0 : settings.player, credentials); !s) return s;
        }
        auto& socket = next->channel.socket;
        if (old && bool(old->server) == server && old->channel.server == endpoint) socket = old->channel.socket;
        else {
            socket = std::make_shared<Datagram>();
            if (auto s = socket->open(server ? endpoint : Endpoint{}); !s) return s;
        }
        if (server) next->server = std::make_unique<scene_wire::Server>();
        else next->client = std::make_unique<scene_wire::Client>(bytes, settings.secure);
        state_ = std::move(next);
        return {};
    }

    template<class Capture, class Apply>
    requires requires(Capture& capture, Apply& apply, scene_wire::Buffer out, transport::Bytes in) {
        { capture(out) } -> std::same_as<Status>;
        { apply(in) } -> scene_wire::Applied;
    }
    [[nodiscard]] Status tick(auto& runtime, Capture&& capture, Apply&& apply,
                              unsigned now = transport::Link::milliseconds()) {
        return run(runtime, capture, apply, now, static_cast<void*>(nullptr), nullptr);
    }
    [[nodiscard]] Status tick(auto& runtime, auto&& capture, auto&& apply, ScenePrediction& prediction,
                              unsigned now = transport::Link::milliseconds()) {
        return run(runtime, capture, apply, now, &runtime, prediction.enabled() ? &prediction : nullptr);
    }
private:
    template<class Runtime> Status run(auto& runtime, auto& capture, auto& apply, unsigned now,
                                        Runtime* objects, ScenePrediction* prediction) {
        if (!state_) return {};
        auto zone = FrameProfiler::zone(runtime, "Network", state_->server ? "Scene server" : "Scene client");
        auto& c = state_->channel;
        if (auto s = c.link.advance(*c.socket, runtime, now); !s) return s;
        auto status = state_->server ? state_->server->advance(c, capture, now, objects, prediction)
                                     : state_->client->advance(c, apply, now, objects, prediction);
        FrameProfiler::network(runtime, c.metrics);
        return status;
    }
};
} // namespace Alpha::Engine::Net
#endif
