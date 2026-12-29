#include "Check.hpp"
#include "../src/examples/Multiplayer/Arena.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <deque>
#include <vector>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;
namespace {
using Wire = DeltaPacket<Arena::Game::State, Arena::Game::Replication>;
void encoding() {
    unsigned char bytes[Datagram::mtu]{};
    Wire::Frame frame;
    frame.players.session = 3;
    frame.players.owner = 1;
    frame.players.tick = ~0u;
    for (unsigned i = 1; i <= Arena::players; ++i) CHECK(frame.players.add(i, {}));
    CHECK(frame.world.add(1, {}) && frame.world.add(2, {}));
    const auto full = MUST(Wire::encode(frame, nullptr, bytes));
    auto small = frame;
    unsigned omitted{};
    CHECK(Wire::fit(small, full, omitted) && !omitted);
    CHECK(Wire::fit(small, full - 1, omitted) && omitted == 1);
    CHECK(Wire::fit(small, 245, omitted) && small.players.count == 1 && small.world.count == 2);
    unsigned char shortPacket[245]{};
    CHECK(MUST(Wire::encode(small, nullptr, shortPacket)) <= sizeof(shortPacket));
    CHECK(!Wire::fit(small, 80, omitted));
    Wire::Window ring;
    bool delta{}, missing{};
    ring.put(MUST(Wire::decode({bytes, full}, ring, delta, missing)));
    CHECK(!delta && !missing);
    frame.players.tick = 0;
    const auto* base = ring.get(frame.players, ~0u);
    CHECK(base);
    const auto unchanged = MUST(Wire::encode(frame, base, bytes));
    CHECK(MUST(Wire::decode({bytes, unchanged}, ring, delta, missing)).players.count == Arena::players);
    frame.players.entities[3].state.character.pose.position.z = -2;
    frame.world.entities[1].state.signal.active = true;
    auto changed = MUST(Wire::encode(frame, base, bytes));
    CHECK(changed == unchanged + sizeof(float) + sizeof(bool) && changed < full / 4);
    auto restored = MUST(Wire::decode({bytes, changed}, ring, delta, missing));
    CHECK(delta && !missing && restored.players.find(4)->character.pose.position.z == -2);
    CHECK(restored.world.find(2)->signal.active && !restored.world.find(1)->signal.active);
    CHECK_ERROR(Wire::decode({bytes, changed - 1}, ring, delta, missing));
    bytes[changed - 1] ^= 1;
    CHECK_ERROR(Wire::decode({bytes, changed}, ring, delta, missing));
    bytes[changed - 1] ^= 1;
    frame.players.session++;
    CHECK(!ring.get(frame.players, ~0u));
    ring.clear();
    CHECK_ERROR(Wire::decode({bytes, changed}, ring, delta, missing));
    CHECK(missing);
}

struct PacketData {
    Endpoint from;
    std::vector<unsigned char> bytes;
};
using Network = std::array<std::deque<PacketData>, 4>;
struct Port {
    static constexpr unsigned mtu = Datagram::mtu;
    Network& wire;
    Endpoint local;
    Status send(Endpoint to, std::span<const unsigned char> bytes) {
        CHECK(to.port < wire.size() && bytes.size() <= mtu);
        wire[to.port].push_back({local, {bytes.begin(), bytes.end()}});
        return {};
    }
    Result<unsigned> receive(Endpoint& from, std::span<unsigned char> bytes) {
        auto& inbox = wire[local.port];
        if (inbox.empty()) return 0u;
        const auto& packet = inbox.front();
        const unsigned size = packet.bytes.size();
        CHECK(size <= bytes.size());
        std::memcpy(bytes.data(), packet.bytes.data(), size);
        from = packet.from;
        inbox.pop_front();
        return size;
    }
};

void session(Runtime& runtime) {
    Network wire;
    Port host{wire, Endpoint::loopback(1)}, left{wire, Endpoint::loopback(2)}, right{wire, Endpoint::loopback(3)};
    const Physics::Queries3D level(Arena::level);
    Arena::Game game{{level, Arena::runner::rig}};
    Arena::Match match{game};
    Arena::Server server;
    Arena::Client a(host.local, 9), b(host.local, 12);
    // Simulated delivery uses the local millisecond clock, including wrap.
    {
        Arena::Client probe(host.local, 7);
        runtime.networkSimulation = {.lagMs=50};
        MUST(probe.tick(runtime, left, game, {}, ~20u));
        runtime.networkSimulation = {.lossPercent=100};
        MUST(probe.tick(runtime, left, game, {}, 28));
        CHECK(wire[1].empty());
        MUST(probe.tick(runtime, left, game, {}, 29));
        CHECK(wire[1].size() == 1 && probe.metrics().delayed == 1 && probe.metrics().simulatedDrops == 2);
        wire[1].clear();
        runtime.networkSimulation = {.lagMs=20};
        MUST(probe.tick(runtime, left, game, {}, 40));
        MUST(probe.reconnect(runtime, 8));
        runtime.networkSimulation = {};
        MUST(probe.tick(runtime, left, game, {}, 60));
        CHECK(wire[1].size() == 1);
        CHECK(MUST(Packet<Arena::Server::Request>::decode(wire[1].front().bytes)).commands.session == 8);
        wire[1].clear();
    }
    unsigned tick{}, ticket{};
    auto run = [&](signed char direction = 0) {
        ++tick;
        MUST(a.tick(runtime, left, game, {.movement={direction}}, tick * 17));
        if (tick >= 100) MUST(b.tick(runtime, right, game, {}, tick * 17));
        MUST(match.advance(runtime));
        MUST(server.tick(runtime, host, match, [&] { return ++ticket; }));
    };
    while (tick < 10) run();
    CHECK(a.latest() && a.world() && a.metrics().fullUpdates == 1 && a.metrics().deltaUpdates > 4);
    // Lose the server update but report it as a baseline. A receiver that
    // doesn't have that exact state must request a full update and stay put.
    wire[2].clear();
    const auto lastGood = a.latest()->tick;
    MUST(a.tick(runtime, left, game, {}, ++tick * 17));
    auto& bytes = wire[1].front().bytes;
    using Request = Packet<Arena::Server::Request>;
    auto ack = MUST(Request::decode(bytes));
    ack.received.tick = tick - 1;
    CHECK(MUST(Request::encode(ack, bytes)) == bytes.size());
    MUST(server.tick(runtime, host, match, [&] { return ++ticket; }));
    run();
    CHECK(a.latest()->tick == lastGood && a.metrics().resyncs == 1);
    run();
    CHECK(a.metrics().fullUpdates == 2 && a.latest()->tick == tick - 1);
    while (tick < 120) run();
    CHECK(b.acknowledged() && b.latest()->count == 2 && b.world()->count == 2);
    CHECK(b.world()->find(2)->signal.active && a.world()->find(2)->signal.active);
    CHECK(b.world()->find(1)->pose.position.x == a.world()->find(1)->pose.position.x);
    const auto bot = b.findWorld(runtime, 1);
    CHECK(bot && bot->id() != match.patrol && !bot->getComponent<AI::Npc>());
    const auto remote = b.latest()->owner;
    const auto former = a.find(runtime, remote)->id();
    const auto plate = a.findWorld(runtime, 2)->id();
    // A malformed new object must not evict or alter a valid player.
    Wire::Frame invalid{*a.latest(), *a.world()};
    ++invalid.players.tick;
    invalid.players.count = 1;
    invalid.world.entities[0].state.pose.position.x = 1000;
    auto& replacement = wire[2].front().bytes;
    replacement.resize(Port::mtu);
    replacement.resize(MUST(Wire::encode(invalid, nullptr, replacement)));
    run();
    CHECK(a.metrics().rejected == 2 && a.find(runtime, remote)->id() == former);
    CHECK(a.latest()->tick == invalid.players.tick - 1 && a.findWorld(runtime, 2)->id() == plate);
    while (tick < 280) run(127);
    CHECK(a.latest()->count == 1 && !a.find(runtime, remote) && !runtime.findObject(former));
    CHECK(!a.findWorld(runtime, 2) && !runtime.findObject(plate) && runtime.findObject(match.plate));
    CHECK(b.findWorld(runtime, 2) && b.latest()->count == 1);
    while (tick < 390) run(-127);
    CHECK(a.latest()->count == 2 && a.find(runtime, remote)->id() != former);
    CHECK(a.findWorld(runtime, 2)->id() != plate);
    CHECK(a.world()->find(2)->signal.active == b.world()->find(2)->signal.active);
    const auto replica = a.findWorld(runtime, 1)->id();
    MUST(a.reconnect(runtime, 27));
    CHECK(!a.world() && !runtime.findObject(replica));
    run();
    run();
    CHECK(a.world() && a.findWorld(runtime, 1)->id() != replica);
    const auto prior = a.acknowledged();
    for (unsigned i = 0; i < 100; ++i) {
        ++tick;
        runtime.networkSimulation = {.lagMs=50, .jitterMs=15, .lossPercent=15};
        MUST(a.tick(runtime, left, game, {}, tick * 17));
        runtime.networkSimulation = {};
        MUST(server.tick(runtime, host, match, [&] { return ++ticket; }));
    }
    CHECK(a.metrics().simulatedDrops && a.metrics().delayed && a.acknowledged() > prior + 50);
}
}

int main(int, char** argv) {
    encoding();
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    session(runtime);
}
