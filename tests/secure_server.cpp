#include "Check.hpp"
#include "../src/examples/Multiplayer/Arena.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SecureDatagram.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace Alpha::Engine;
namespace {
using Net::SceneCredentials;
using Net::SecureDatagram;
using Net::Endpoint;
using KeyBytes = std::array<unsigned char, 32>;

void includeKey(SceneCredentials& keys, unsigned slot) {
    KeyBytes key;
    MUST(SceneCredentials::generate(key));
    MUST(keys.set(slot, key));
    Net::scene_security::clear(key);
}

void protectedArena(Runtime& runtime, Arena::Game game) {
    SceneCredentials keys, invalid, empty;
    includeKey(keys, 1);
    includeKey(keys, 2);
    includeKey(invalid, 1);
    SecureDatagram server, one, other, wrong, duplicate;
    Net::Datagram plain;
    CHECK_ERROR(server.openServer(Endpoint::loopback(0), &empty));
    MUST(server.openServer(Endpoint::loopback(0), &keys));
    const auto host = MUST(server.local());
    CHECK_ERROR(one.openClient(host, 0, &keys));
    CHECK_ERROR(one.openClient(host, 3, &keys));
    MUST(one.openClient(host, 1, &keys));
    MUST(other.openClient(host, 2, &keys));
    MUST(wrong.openClient(host, 1, &invalid));
    MUST(duplicate.openClient(host, 1, &keys));
    MUST(plain.open(Endpoint::loopback(0)));

    Arena::Match match{game};
    Arena::Server authority;
    Arena::Client a(host, 11), b(host, 12), bad(host, 13), raw(host, 14), second(host, 15);
    auto advance = [&] {
        MUST(match.advance(runtime));
        MUST(authority.tick(runtime, server, match, [&] { return server.ticket(); }, 40));
    };
    for (unsigned i = 0; i < 10; ++i) {
        MUST(raw.tick(runtime, plain, game, {}, i));
        MUST(bad.tick(runtime, wrong, game, {}, i));
        advance();
    }
    CHECK(!authority.metrics().sentPackets && !authority.metrics().peers && authority.metrics().rejected);
    for (unsigned i = 10; i < 40; ++i) {
        MUST(a.tick(runtime, one, game, {.movement={127}}, i));
        MUST(b.tick(runtime, other, game, {.movement={-127}}, i));
        advance();
    }
    CHECK(authority.metrics().peers == 2 && a.acknowledged() && b.acknowledged());
    CHECK(a.latest()->owner != b.latest()->owner && a.latest()->count == 2);
    const unsigned owner = a.latest()->owner;
    MUST(a.reconnect(runtime, 4321));
    for (unsigned i = 40; i < 65; ++i) {
        MUST(second.tick(runtime, duplicate, game, {}, i));
        MUST(a.tick(runtime, one, game, {}, i));
        MUST(b.tick(runtime, other, game, {}, i));
        advance();
    }
    CHECK(a.acknowledged() && a.latest()->owner == owner && authority.metrics().reconnects == 1);
    CHECK(!second.acknowledged() && !bad.acknowledged() && !raw.acknowledged());
    CHECK(authority.metrics().peers == 2 && authority.metrics().deltaUpdates && a.metrics().worldObjects);
    for (unsigned i = 65; i < 145; ++i) {
        MUST(second.tick(runtime, duplicate, game, {}, i));
        advance();
    }
    CHECK(second.acknowledged() && authority.metrics().peers == 1 && second.latest()->owner != owner);
    server.close();
    CHECK_ERROR(authority.tick(runtime, server, match, [&] { return server.ticket(); }));
}

void isolation() {
    using namespace Net::scene_security;
    SceneCredentials keys;
    includeKey(keys, 1);
    Protection scene, server, client;
    MUST(scene.start(0, &keys));
    MUST(server.start(0, &keys, Protection::Protocol::authority));
    MUST(client.start(1, &keys, Protection::Protocol::authority));
    std::array<unsigned char, 3> message{4, 5, 6};
    std::array<unsigned char, Net::Datagram::mtu> sealed{};
    auto length = MUST(client.seal(client.local(), message, sealed));
    auto copy = sealed;
    std::span<Byte> rejected{copy.data(), length};
    Protection::Incoming incoming;
    CHECK(!scene.open(rejected, incoming));
    CHECK(rejected.empty() && incoming.identity == Identity{} && incoming.number == 0);
    std::span<Byte> payload{sealed.data(), length};
    CHECK(server.open(payload, incoming) && std::ranges::equal(payload, message));
    CHECK(payload.data() == sealed.data() + 30 && incoming.identity == client.local() && incoming.number == 1);
}

void replay() {
    SceneCredentials keys;
    includeKey(keys, 8);
    SecureDatagram server, client;
    MUST(server.openServer(Endpoint::loopback(0), &keys));
    const auto address = MUST(server.local());
    MUST(client.openClient(address, 8, &keys));
    MUST(client.begin(address, 11));
    const auto from = MUST(client.local());
    const std::array<unsigned char, 3> input{2, 3, 4};
    const auto wire = MUST(client.protect(address, input));
    std::array<unsigned char, Net::Datagram::mtu> scratch;
    for (unsigned i = 0; i < 3; ++i) {
        std::ranges::copy(wire, scratch.begin());
        std::span<unsigned char> bytes(scratch.data(), wire.size());
        if (!i) {
            CHECK(server.unprotect(from, bytes) && std::ranges::equal(bytes, input));
            server.accepted(from, 11);
        } else {
            const auto endpoint = i == 1 ? from : Endpoint::loopback(from.port == 1 ? 2 : 1);
            CHECK(!server.unprotect(endpoint, bytes) && bytes.empty());
            CHECK(std::all_of(scratch.begin() + 30, scratch.begin() + 30 + input.size(),
                              [](unsigned char b) { return !b; }));
        }
    }
}

void bench(Runtime& runtime, Arena::Game game, auto& server, auto& peer, const char* label) {
    constexpr unsigned count = 5000, warmup = 100;
    Arena::Match match{game};
    Arena::Server authority;
    Arena::Client client(MUST(server.local()), 31);
    std::vector<double> samples(count);
    for (unsigned i = 0; i < count + warmup; ++i) {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        MUST(client.tick(runtime, peer, game, {.movement={127}}, i * 16));
        MUST(match.advance(runtime));
        MUST(authority.tick(runtime, server, match, [&] { return std::uint64_t(31); }));
        if (i >= warmup) samples[i - warmup] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    CHECK(client.acknowledged() >= count && authority.metrics().peers == 1);
    std::ranges::sort(samples);
    std::printf("Arena %s, p50 %.3f us p95 %.3f us client %.1f B/tick\n", label,
        samples[count / 2], samples[count * 95 / 100], double(client.metrics().sentBytes) / (count + warmup));
}
}

int main(int argc, char** argv) {
    if (!Net::SceneCredentials::available()) return 77;
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    const Physics::Queries3D level(Arena::level);
    Arena::Game game{{level, Arena::runner::rig}};
    isolation();
    replay();
    protectedArena(runtime, game);
    if (argc > 1 && std::string_view(argv[1]) == "--bench") {
        Net::Datagram server, client;
        for (auto* socket : {&server, &client}) MUST(socket->open(Endpoint::loopback(0)));
        bench(runtime, game, server, client, "plain");
        SceneCredentials keys;
        includeKey(keys, 1);
        SecureDatagram host, peer;
        MUST(host.openServer(Endpoint::loopback(0), &keys));
        MUST(peer.openClient(MUST(host.local()), 1, &keys));
        bench(runtime, game, host, peer, "secure");
    }
}
