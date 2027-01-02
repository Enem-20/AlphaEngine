#include "Check.hpp"
#include <Alpha/Engine/SceneSession.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;
namespace {
using namespace scene_security;
using DatagramBuffer = std::array<unsigned char, Datagram::mtu>;
struct Host {
    FrameProfiler* profiler_{};
    Simulation networkSimulation{};
};

void credentials() {
    static_assert(!std::is_copy_constructible_v<SceneCredentials>);
    static_assert(!std::is_move_constructible_v<Protection>);
    SceneCredentials keys;
    scene_security::Key blank{};
    CHECK_ERROR(keys.set(1, blank));
    CHECK_ERROR(keys.setHex(1, "short"));
    CHECK_ERROR(keys.setHex(1, std::string(64, 'g')));
    CHECK_ERROR(keys.setHex(1, std::string(64, '0')));
    CHECK_ERROR(keys.setHex(0, std::string(64, '2')));
    CHECK_ERROR(keys.setHex(9, std::string(64, '2')));
    MUST(keys.setHex(1, std::string(64, 'a')));
    CHECK_ERROR(keys.setHex(2, std::string(64, 'A')));
    SceneSession session;
    CHECK_ERROR(session.open({.role=1, .port=0, .address="0.0.0.0"}, 1, 4));
    CHECK_ERROR(session.open({.role=2, .address="192.0.2.1"}, 1, 4));
    CHECK_ERROR(session.open({.role=2, .secure=true, .player=2}, 1, 4, nullptr, &keys));
    CHECK(!session.active());
    SceneCredentials empty;
    CHECK_ERROR(session.open({.role=1, .secure=true}, 1, 4, nullptr, &empty));
}

void integrity() {
    scene_security::Key key{}, other{};
    MUST(SceneCredentials::generate(key));
    MUST(SceneCredentials::generate(other));
    SceneCredentials keys, bad;
    MUST(keys.set(1, key));
    MUST(keys.set(2, other));
    MUST(bad.set(1, other));
    Protection sender, receiver, stranger, second;
    MUST(sender.start(1, &keys));
    MUST(receiver.start(0, &keys));
    MUST(stranger.start(0, &bad));
    MUST(second.start(2, &keys));
    const auto client = sender.local();
    const std::array<Byte, 24> data{7, 9, 4, 2, 42, 71, 15};
    DatagramBuffer buffer{}, reply{}, next{};
    auto size = MUST(sender.seal(client, data, buffer));
    CHECK(size == data.size() + Protection::overhead);
    CHECK(std::search(buffer.begin(), buffer.begin() + size, data.begin(), data.end()) == buffer.begin() + size);
    // Each receive consumes a fresh copy, including rejected and replayed packets.
    auto read = [&](Protection& target, DatagramBuffer packet, unsigned length) {
        std::span<Byte> bytes(packet.data(), length);
        const Protection::Incoming sentinel{{7, {42}}, 91};
        auto incoming = sentinel;
        if (!target.open(bytes, incoming)) {
            CHECK(bytes.empty() && incoming.identity == sentinel.identity && incoming.number == sentinel.number);
            return false;
        }
        CHECK(bytes.data() == packet.data() + 30);
        CHECK(std::ranges::equal(bytes, data) && incoming.identity == client);
        return true;
    };
    CHECK(!read(stranger, buffer, size) && !read(sender, buffer, size));
    for (unsigned i = 0; i < size; ++i) {
        auto changed = buffer;
        changed[i] ^= 1;
        CHECK(!read(receiver, changed, size));
    }
    CHECK(!read(receiver, buffer, 0) && !read(receiver, buffer, Protection::overhead));
    CHECK(!read(receiver, buffer, size - 1) && !read(receiver, buffer, size + 1));
    CHECK(read(receiver, buffer, size));
    CHECK(MUST(receiver.seal(client, data, reply)) == size);
    CHECK(MUST(receiver.seal(client, data, next)) == size);
    CHECK(!read(second, next, size) && !read(receiver, next, size));
    CHECK(read(sender, next, size) && read(sender, reply, size));
    CHECK(!read(sender, next, size) && !read(sender, reply, size));
    std::span<Byte> duplicate{reply.data(), size};
    Protection::Incoming rejected;
    CHECK(!sender.open(duplicate, rejected) && duplicate.empty());
    CHECK(std::all_of(reply.begin() + 30, reply.begin() + size - 16, [](Byte b) { return !b; }));
    sender.refresh();
    CHECK(!read(sender, next, size));
    scene_security::Window window;
    CHECK(window.admit(1) && window.admit(65) && window.admit(2));
    CHECK(!window.admit(2) && !window.admit(0) && !window.admit(1));
}

// Exercise both directions against libsodium's one-shot XChaCha20-Poly1305
// API. Keep the wire layout independent of the engine's header helpers.
void wirePacket(Protection& sender, Protection& receiver, const Identity& client,
                const scene_security::Key& key, Byte protocol, Byte direction,
                std::uint64_t number, Bytes payload) {
    constexpr unsigned header = 30, tag = 16;
    const auto& sodium = Sodium::get();
    std::array<Byte, header + 16> ad{'A', 'N', 'S', protocol, direction, Byte(client.player)};
    std::ranges::copy(sender.local().connection, ad.begin() + 6);
    for (unsigned i = 0; i < 8; ++i) ad[22 + i] = Byte(number >> (8 * i));
    std::ranges::copy(client.connection, ad.begin() + header);
    DatagramBuffer packet, plain;
    const auto size = MUST(sender.seal(client, payload, packet));
    CHECK(size == header + payload.size() + tag);
    CHECK(std::equal(packet.begin(), packet.begin() + header, ad.begin()));
    Sodium::Length written{};
    CHECK(sodium.decrypt(plain.data(), &written, nullptr, packet.data() + header, size - header,
                         ad.data(), ad.size(), ad.data() + 6, key.data()) == 0);
    CHECK(written == payload.size() && std::ranges::equal(payload, Bytes(plain.data(), written)));

    // Use disjoint nonces for the independent sender and exercise all 64 bits.
    ad[29] |= 0x80;
    std::copy_n(ad.begin(), header, packet.begin());
    CHECK(sodium.encrypt(packet.data() + header, &written, payload.data(), payload.size(),
                         ad.data(), ad.size(), nullptr, ad.data() + 6, key.data()) == 0);
    CHECK(written == size - header);
    for (bool altered : {true, false}) {
        // Keep a guard after every datagram, including maximum-size frames.
        std::array<Byte, Datagram::mtu + 16> buffer;
        std::copy_n(packet.data(), size, buffer.begin());
        std::fill_n(buffer.data() + size, 16, Byte{0xa5});
        if (altered) buffer[6] ^= 1;
        std::span<Byte> received(buffer.data(), size);
        Protection::Incoming incoming;
        CHECK(receiver.open(received, incoming) == !altered);
        CHECK(std::all_of(buffer.data() + size, buffer.data() + size + 16, [](Byte b) { return b == 0xa5; }));
        if (altered) {
            CHECK(received.empty() && incoming.identity == Identity{} && incoming.number == 0);
        } else {
            CHECK(received.data() == buffer.data() + header && std::ranges::equal(received, payload));
            CHECK(incoming.identity == client && incoming.number == (number | (std::uint64_t{1} << 63)));
        }
    }
}

void interoperability() {
    scene_security::Key firstKey, lastKey;
    MUST(SceneCredentials::generate(firstKey));
    MUST(SceneCredentials::generate(lastKey));
    SceneCredentials keys;
    MUST(keys.set(1, firstKey));
    MUST(keys.set(8, lastKey));
    DatagramBuffer payload;
    for (unsigned i = 0; i < payload.size(); ++i) payload[i] = Byte(i);
    for (const auto protocol : {Protection::Protocol::scene, Protection::Protocol::authority}) {
        const Byte version = protocol == Protection::Protocol::scene ? 1 : 2;
        Protection server, first, last, replacement;
        MUST(server.start(0, &keys, protocol));
        MUST(first.start(1, &keys, protocol));
        MUST(last.start(8, &keys, protocol));
        auto exchange = [&](Protection& client, const scene_security::Key& key,
                            unsigned sent, unsigned replies, unsigned length) {
            const Bytes message(payload.data(), length);
            wirePacket(client, server, client.local(), key, version, 1, sent, message);
            wirePacket(server, client, client.local(), key, version, 2, replies, message);
        };
        unsigned sequence{};
        for (unsigned length : {1u, 63u, 64u, 65u, 1024u, Protection::mtu}) {
            ++sequence;
            exchange(first, firstKey, sequence, sequence, length);
            exchange(last, lastKey, sequence, sequence, length);
        }
        first.refresh();
        exchange(first, firstKey, 1, ++sequence, 17);
        MUST(replacement.start(1, &keys, protocol));
        exchange(replacement, firstKey, 1, ++sequence, Protection::mtu);
        exchange(first, firstKey, 2, ++sequence, 64);
        server.refresh();
        replacement.refresh();
        exchange(replacement, firstKey, 1, 1, 1);
    }
    scene_security::clear(firstKey);
    scene_security::clear(lastKey);
}

struct Peer {
    Host host;
    SceneSession session;
    std::vector<Byte> image;
    unsigned applied{};
    explicit Peer(unsigned bytes) : image(bytes) {}
    void start(const SceneCredentials& keys, unsigned port = 0, unsigned player = 1) {
        NetworkSession config{.role=port ? 2u : 1u, .port=port, .secure=true, .player=player};
        MUST(session.open(config, 79, unsigned(image.size()), nullptr, &keys));
        CHECK(session.secure());
    }
    void tick(unsigned time) {
        MUST(session.tick(host, [&](auto out) -> Status {
            std::ranges::copy(image, out.begin());
            return {};
        }, [&](auto in) -> Status {
            std::ranges::copy(in, image.begin());
            ++applied;
            return {};
        }, time));
    }
};

void session() {
    constexpr unsigned size = SceneSession::maxBytes;
    SceneCredentials keys, invalid;
    scene_security::Key key{}, other{};
    MUST(SceneCredentials::generate(key));
    MUST(SceneCredentials::generate(other));
    MUST(keys.set(1, key));
    MUST(invalid.set(1, other));
    Peer server(size), client(size), wrong(size), duplicate(size), plain(size);
    server.start(keys);
    const auto port = MUST(server.session.local()).port;
    client.start(keys, port);
    wrong.start(invalid, port);
    duplicate.start(keys, port);
    MUST(plain.session.open({.role=2, .port=port}, 79, size));
    unsigned now{};
    for (unsigned i = 0; i < 10; ++i) {
        wrong.tick(now);
        plain.tick(now);
        server.tick(now);
        now += 34;
    }
    CHECK(!server.session.metrics().peers && !server.session.metrics().sentPackets && server.session.metrics().rejected);
    std::ranges::fill(server.image, 89);
    for (unsigned i = 0; i < 25; ++i) {
        client.tick(now);
        server.tick(now);
        now += 34;
    }
    CHECK(client.applied && client.image == server.image && server.session.metrics().peers == 1);
    CHECK(client.session.metrics().fragmentsReceived > 1 && client.session.metrics().deltaUpdates);
    server.image.back() = 0;
    for (unsigned i = 0; i < 10; ++i) {
        wrong.tick(now);
        duplicate.tick(now);
        client.tick(now);
        server.tick(now);
        now += 34;
    }
    CHECK(!wrong.applied && !duplicate.applied && !plain.applied && client.image == server.image);
    now += 5100;
    for (unsigned i = 0; i < 20; ++i) {
        duplicate.tick(now);
        server.tick(now);
        now += 34;
    }
    CHECK(duplicate.applied && duplicate.image == server.image);
}

void storage(bool report) {
    static_assert(sizeof(Protection::Incoming) <= 40);
    SceneCredentials keys;
    Protection client, one, eight;
    CHECK_ERROR(client.start(8, &keys));
    scene_security::Key key;
    for (unsigned player = 8; player; --player) {
        MUST(SceneCredentials::generate(key));
        MUST(keys.set(player, key));
        if (player == 8) MUST(one.start(0, &keys));
    }
    scene_security::clear(key);
    MUST(client.start(8, &keys));
    MUST(eight.start(0, &keys));
    CHECK_ERROR(client.start(1, &keys));
    CHECK(client.storageBytes() == one.storageBytes() && one.storageBytes() < eight.storageBytes());
    CHECK(eight.storageBytes() <= 1592);
    DatagramBuffer packet;
    const std::array<Byte, 1> message{8};
    CHECK_ERROR(one.seal({1, {}}, message, packet));
    const auto size = MUST(client.seal(client.local(), message, packet));
    std::span<Byte> bytes(packet.data(), size);
    Protection::Incoming incoming;
    CHECK(one.open(bytes, incoming) && incoming.identity.player == 8 && incoming.number == 1);
    if (report) std::printf("Protection storage 1 key %zu B, 8 keys %zu B (excluding allocator)\n",
                            one.storageBytes(), eight.storageBytes());
}

// Isolate an authenticated packet from socket, simulation and delta costs.
void benchmarkPacket(unsigned bytes) {
    SceneCredentials keys;
    scene_security::Key key;
    MUST(SceneCredentials::generate(key));
    MUST(keys.set(1, key));
    scene_security::clear(key);
    Protection sender, receiver;
    MUST(sender.start(1, &keys));
    MUST(receiver.start(0, &keys));
    const auto client = sender.local();
    DatagramBuffer payload{}, packet;
    Protection::Incoming incoming;
    auto once = [&] {
        ++payload[0];
        std::span<Byte> sealed(packet.data(), MUST(sender.seal(client, Bytes(payload.data(), bytes), packet)));
        CHECK(receiver.open(sealed, incoming));
        CHECK(sealed.size() == bytes && sealed.front() == payload.front());
    };
    constexpr unsigned count = 2000, warmup = 100;
    std::array<double, 21> times;
    for (unsigned i = 0; i < warmup; ++i) once();
    for (double& time : times) {
        auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < count; ++i) once();
        time = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / count;
    }
    CHECK(incoming.number == warmup + count * times.size());
    std::ranges::sort(times);
    std::printf("Protection %u B seal + open median %.1f ns/packet\n", bytes, times[times.size()/2]);
}

void benchmark(bool dense) {
    constexpr unsigned count = 10000, warmup = 100, size = 1024;
    SceneCredentials keys;
    scene_security::Key key;
    MUST(SceneCredentials::generate(key));
    MUST(keys.set(1, key));
    Peer server(size), client(size);
    server.start(keys);
    client.start(keys, MUST(server.session.local()).port);
    std::vector<double> samples(count);
    std::uint64_t before{};
    for (unsigned i = 0; i < warmup + count; ++i) {
        if (i == warmup) before = server.session.metrics().sentBytes;
        if (dense) std::ranges::fill(server.image, Byte(i));
        else ++server.image[i % size];
        const auto start = std::chrono::steady_clock::now();
        client.tick(i * 34);
        server.tick(i * 34);
        if (i >= warmup)
            samples[i - warmup] = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    }
    CHECK(client.applied >= count);
    std::ranges::sort(samples);
    std::printf("Secure localhost 1024 B %s p50 %.3f us p95 %.3f us server %.1f B/tick\n",
                dense ? "full" : "sparse", samples[count/2], samples[count*95/100],
                double(server.session.metrics().sentBytes - before) / count);
}
}

int main(int argc, char** argv) {
    credentials();
    if (!SceneCredentials::available()) {
        std::puts("libsodium unavailable, secure sessions fail closed");
        return 77;
    }
    integrity();
    interoperability();
    session();
    const bool bench = argc > 1 && std::string_view(argv[1]) == "--bench";
    storage(bench);
    if (bench) {
        for (auto bytes : {72u, 177u, 1024u, Protection::mtu}) benchmarkPacket(bytes);
        benchmark(true);
        benchmark(false);
    }
}
