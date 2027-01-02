#include "NetworkPort.hpp"
#include <Alpha/Engine/NetworkSession.hpp>
#include <Alpha/Engine/SecureDatagram.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <algorithm>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;

namespace {
// Existing library adapters can return a read-only view they own.
struct ViewTransport {
    std::array<unsigned char, 2> decoded{7, 9};
    Datagram socket;
    Datagram& datagrams() { return socket; }
    Result<transport::Bytes> protect(Endpoint, transport::Bytes bytes) { return bytes; }
    bool unprotect(Endpoint, transport::Bytes& bytes) {
        if (bytes.empty() || bytes[0] != 1) return false;
        bytes = decoded;
        return true;
    }
};
static_assert(transport::ProtectedSocket<ViewTransport> && !transport::OpensInPlace<ViewTransport>);
static_assert(transport::ProtectedSocket<SecureDatagram> && transport::OpensInPlace<SecureDatagram>);

void adapter() {
    ViewTransport reader;
    std::array<unsigned char, 1> wire{1};
    CHECK(transport::authenticate(reader, {}, wire).data() == reader.decoded.data());
    wire.front() = 0;
    CHECK(transport::authenticate(reader, {}, wire).empty());
    CHECK(transport::authenticate(reader.socket, {}, wire).data() == wire.data());
}

struct Inventory {
    static constexpr auto type = "Inventory.v1";
    unsigned gold{}, slots[64]{};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=transient]] unsigned local{};
    struct Nested {
        unsigned persistent{};
        [[=transient]] unsigned local{};
    } nested;
#endif
};

struct Marker {
    static constexpr auto type = "Marker.v1";
    float x{};
    unsigned mood{};
};

struct Buy { unsigned item{}; };
struct Award { unsigned points{}; };

struct Rules {
    using State = Replicate<Inventory>;
    using Input = unsigned;
    using Item = Replicate<Marker>;
    using Replication = Delta<1, Item, 2, 8, 5>;
    using Messages = Reliable<Buy, Award, 2, 2>;
    unsigned now{}, buyer{}, calls{}, events{};
    Status step(State& s, Input input) const {
        s.value.gold += input;
        return {};
    }
    bool different(const State& a, const State& b) const { return a.value.gold != b.value.gold; }
    bool valid(Input input) const { return input <= 2; }
    bool valid(const State& s) const { return s.value.gold < 1000; }
    bool valid(const Item& m) const { return m.value.x >= 0; }
    bool valid(Buy call) const { return call.item <= 5; }
    bool valid(Award event) const { return event.points <= 5; }
    void rpc(Runtime&, unsigned player, Buy call) {
        buyer = player;
        calls = calls * 10 + call.item;
    }
    void event(Runtime&, Award event) { events = events * 10 + event.points; }
    Result<GameObject*> spawn(Runtime& r, unsigned) const {
        auto* object = MUST(r.createObject("Player"));
        auto* inv = MUST(object->addComponent(Inventory{}));
        inv->slots[63] = 42;
        return object;
    }
    Result<GameObject*> spawnWorld(Runtime& r, unsigned, const Item& m) const {
        auto* object = MUST(r.createObject("Marker"));
        MUST(object->addComponent(m.value));
        return object;
    }
    static unsigned priority(const State&, const Snapshot<Item, 2>::Entity& entry) { return entry.id; }
    Status world(Runtime&, const State&, Snapshot<Item, 2>& out) {
        ++now;
        CHECK(out.add(1, {{float(now), now}}));
        CHECK(out.add(2, {{0, 0}}));
        return {};
    }
};

void priority() {
    Snapshot<int, 3> entries;
    auto score = [](const auto& e) { return e.state; };
    CHECK(entries.add(1, -1));
    CHECK(entries.select(2, 1, score, 1));
    CHECK(entries.select(3, 1, score, 1));
    CHECK(entries.select(4, 5, score, 1));
    CHECK(entries.select(5, 0, score, 1));
    CHECK(entries.entities[0].id == 1 && entries.entities[1].id == 4 && entries.entities[2].id == 2);
    CHECK(!entries.select(4, 2, score, 1));

    using Wire = DeltaPacket<int, Delta<2, int, 2>>;
    Wire::Frame f;
    f.players.owner = 1;
    CHECK(f.players.add(1, -1) && f.players.add(2, 2));
    CHECK(f.world.add(10, 5) && f.world.add(11, 1));
    unsigned omitted{};
    CHECK(Wire::fit(f, Wire::maxSize - 1, omitted, [&](auto& a, auto& b) { return score(a) > score(b); }));
    CHECK(omitted == 1 && f.players.count == 2 && f.world.count == 1 && f.world.find(10));

    History<int, 1, 4> history;
    Snapshot<int, 1> hitboxes{.tick = ~1u};
    CHECK(hitboxes.add(7, 8));
    history.push(hitboxes);
    CHECK(history.rewind(1, ~1u, 3) && !history.rewind(1, ~1u, 2) && !history.rewind(~2u, ~1u, 3));
}

void session(Runtime& runtime) {
    network_test::Network wire;
    network_test::Port<128> host{wire, Endpoint::loopback(1)}, port{wire, Endpoint::loopback(2)};
    Rules authority, game;
    Server<Rules, 1, 4> server;
    Client<Rules, 1, 4> client(host.local, 44);
    FrameProfiler incoming, outgoing;
    incoming.record(true);
    outgoing.record(true);
    unsigned tick{};
    auto step = [&] {
        {
            auto frame = incoming.frame(runtime);
            MUST(client.tick(runtime, port, game, 1, ++tick * 16));
        }
        {
            auto frame = outgoing.frame(runtime);
            MUST(server.tick(runtime, host, authority, [] { return 7854u; }));
        }
    };
    CHECK_ERROR(server.event(1, Award{1}));
    step();
    step();
    auto& received = wire[2];
    CHECK(received.size() == 4 && server.metrics().fragmentsSent == 4);
    auto old = received.front();
    received.pop_front();
    received.push_back(received.front());
    received.front().bytes.back() ^= 1;
    step();
    CHECK(!client.latest() && client.metrics().rejected == 1);
    std::reverse(received.begin(), received.end());
    received.push_front(received.front());
    step();
    CHECK(client.latest() && client.latest()->tick == 3 && client.world()->entities[0].id == 2);
    CHECK(client.metrics().fragmentsReceived == 7 && client.metrics().stale == 1);
    CHECK(client.predicted().value.slots[63] == 42 && !server.omitted());
    const auto owner = client.latest()->owner;
    auto* inventory = client.find(runtime, owner)->getComponent<Inventory>();
#if ALPHA_HAS_STATIC_REFLECTION
    inventory->local = 47;
    inventory->nested.local = 91;
#endif
    received.push_back(old); // The missing piece from tick #2 must not roll back tick #4.
    for (unsigned i = 0; i < 5; ++i) step();
    CHECK(client.latest()->tick == tick - 1 && client.metrics().deltaUpdates >= 4);
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(inventory->local == 47 && inventory->nested.local == 91);
#endif
    const auto marker = client.findWorld(runtime, 1)->getComponent<Marker>();
    const auto current = client.world()->find(1)->value;
    CHECK(marker->x == current.x - 2 && marker->mood == current.mood - 2);
    MUST(client.present(runtime, game, .5f));
    CHECK(marker->x == current.x - 1.5f && marker->mood == current.mood - 2);
    CHECK(client.world()->find(1)->value.x == current.x);
    CHECK_ERROR(client.present(runtime, game, 1.5f));
    CHECK(Projection<Rules::State>::ready(*client.find(runtime, owner), {}));
    const auto sent = outgoing.network().traffic.entries(), rx = incoming.network().traffic.entries();
    CHECK(sent.size() == 2 && rx.size() == 2);
    CHECK(sent[0].sentBytes >= 520 && sent[1].sentBytes > 0);
    CHECK(rx[0].receivedBytes >= 260 && rx[1].receivedBytes > 0 && !rx[1].sentBytes);
    CHECK(std::string_view(rx[0].name).starts_with("Inventory"));

    MUST(client.call(Buy{1}));
    MUST(client.call(Buy{2}));
    CHECK_ERROR(client.call(Buy{3}));
    MUST(server.event(owner, Award{3}));
    MUST(server.event(owner, Award{4}));
    CHECK_ERROR(server.event(owner, Award{5}));
    step();
    CHECK(authority.calls == 1 && authority.buyer == owner && !game.events);
    CHECK(received.size() == 3 && transport::tagged<reliable::Receipt>(received.front().bytes));
    received.pop_front(); // ACK for Buy lost, must not apply the purchase twice.
    auto oldEvent = received.front();
    received.pop_front(); // First Award lost entirely.
    for (unsigned i = 0; i < 10; ++i) step();
    CHECK(authority.calls == 12 && game.events == 34 && !client.pendingCalls());
    CHECK(server.metrics().retries && client.metrics().retries);
    CHECK(server.metrics().reliableReceived == 2 && client.metrics().reliableReceived == 2);
    MUST(client.call(Buy{6}));
    MUST(client.call(Buy{3}));
    for (unsigned i = 0; i < 6; ++i) step();
    CHECK(authority.calls == 123 && !client.pendingCalls());
    MUST(client.call(Buy{4}));
    MUST(client.reconnect(runtime, 45));
    received.push_front(oldEvent);
    received.push_front(old);
    for (unsigned i = 0; i < 6; ++i) step();
    CHECK(client.latest() && client.latest()->session == 45 && client.latest()->owner == owner);
    CHECK(game.events == 34 && authority.calls == 123);
    MUST(client.call(Buy{4}));
    MUST(server.event(owner, Award{2}));
    for (unsigned i = 0; i < 5; ++i) step();
    CHECK(game.events == 342 && authority.calls == 1234);
}
void protectedMessages(Runtime& runtime) {
    SceneCredentials keys;
    std::array<unsigned char, 32> key;
    MUST(SceneCredentials::generate(key));
    MUST(keys.set(2, key));
    scene_security::clear(key);
    SecureDatagram host, guest;
    MUST(host.openServer(Endpoint::loopback(0), &keys));
    const auto address = MUST(host.local());
    MUST(guest.openClient(address, 2, &keys));
    Rules authority, game;
    Server<Rules, 1, 4> server;
    Client<Rules, 1, 4> client(address, 55);
    unsigned time{};
    auto advance = [&] {
        MUST(client.tick(runtime, guest, game, 1, ++time * 16));
        MUST(server.tick(runtime, host, authority, [&] { return host.ticket(); }));
    };
    for (unsigned i = 0; i < 16 && !client.latest(); ++i) advance();
    CHECK(client.latest());
    auto owner = client.latest()->owner;
    MUST(client.call(Buy{3}));
    MUST(server.event(owner, Award{2}));
    for (unsigned i = 0; i < 16; ++i) advance();
    CHECK(owner == authority.buyer && !client.pendingCalls() && authority.calls == 3 && game.events == 2);
    CHECK(server.metrics().reliableReceived == 1 && client.metrics().reliableReceived == 1);
}
} // namespace

int main(int, char** argv) {
    adapter();
    priority();
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    session(runtime);
    if (SceneCredentials::available()) protectedMessages(runtime);
}
