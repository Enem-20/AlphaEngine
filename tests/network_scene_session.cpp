#include "Check.hpp"
#include <Alpha/Engine/SceneSession.hpp>
#include <algorithm>
#include <chrono>
#include <thread>

using namespace Alpha::Engine;
using Net::SceneSession;
using Net::transport::Bytes;
using Buffer = std::span<unsigned char>;
namespace wire = Net::scene_wire;

namespace {
constexpr std::uint64_t schema = 0x123456789abcdef0;
struct Host {
    FrameProfiler* profiler_{};
    Net::Simulation networkSimulation{};
};

struct Replica {
    Host host;
    NetworkSession config;
    SceneSession session;
    std::vector<unsigned char> data;
    unsigned captures{}, applies{};
    bool reject{};
    Replica(unsigned size, unsigned serverPort = 0) : data(size) {
        config.role = serverPort ? 2 : 1;
        config.port = serverPort;
        MUST(session.open(config, schema, size));
    }

    unsigned port() const { return MUST(session.local()).port; }
    const Net::Metrics& metrics() const { return session.metrics(); }
    Status tick(unsigned now) {
        auto capture = [&](Buffer out) -> Status {
            CHECK(config.role == 1 && data.size() == out.size());
            std::copy(data.begin(), data.end(), out.begin());
            ++captures;
            return {};
        };
        auto apply = [&](Bytes in) -> Status {
            CHECK(config.role == 2 && data.size() == in.size());
            if (reject) return fail("Rejected by scene");
            std::copy(in.begin(), in.end(), data.begin());
            ++applies;
            return {};
        };
        return session.tick(host, capture, apply, now);
    }
};

void lifecycle() {
    static_assert(!std::is_copy_constructible_v<SceneSession> && std::is_nothrow_move_assignable_v<SceneSession>);
    static_assert(sizeof(SceneSession) == sizeof(void*));
    Replica server(0);
    const auto port = server.port();
    SceneSession staging;
    CHECK_ERROR(staging.open(server.config, schema, SceneSession::maxBytes + 1, &server.session));
    CHECK(!staging.active() && server.session.active());
    CHECK_ERROR(server.session.open({.role=2, .port=0}, schema, 0));
    CHECK(server.port() == port);
    MUST(staging.open(server.config, schema, 0, &server.session));
    CHECK(MUST(staging.local()).port == port);
    server.session = std::move(staging);
    CHECK(server.session.active() && !staging.active() && server.port() == port);
    Replica client(0, port);
    for (unsigned now = 0; now < 500; now += 34) {
        MUST(client.tick(now));
        MUST(server.tick(now));
    }
    CHECK(server.captures && client.applies);
    MUST(server.session.open({}, schema, 0));
    CHECK(!server.session.active() && !server.metrics().sentPackets);
    CHECK_ERROR(server.session.local());
    MUST(server.tick(500));
    server.session.close();
}

void schedule() {
    wire::Channel channel{schema, {}, 1, 30};
    unsigned ticks{};
    for (unsigned ms = 0; ms < 1000; ++ms) {
        const auto now = ms - 500;
        ticks += channel.due(now);
        CHECK(!channel.due(now));
    }
    CHECK(ticks == 30 && channel.due(10000) && !channel.due(10000));
}

void validation() {
    Replica server(2048);
    Net::Datagram sender;
    MUST(sender.open(Net::Endpoint::loopback(0)));
    auto address = MUST(server.session.local());
    unsigned char buffer[Net::Datagram::mtu];
    wire::Request request{schema + 1, 0, 42, 1, 2048};
    unsigned now{};
    auto send = [&] {
        const unsigned size = MUST(Net::Packet<wire::Request>::encode(request, buffer));
        MUST(sender.send(address, {buffer, size}));
        MUST(server.tick(now += 34));
        return size;
    };
    send();
    request.schema = schema;
    request.size = 12;
    send();
    request.size = 2048;
    request.ticket = 54;
    send();
    CHECK(!server.metrics().sentPackets && !server.captures);
    request.ticket = 0;
    const auto size = send();
    Net::Endpoint from;
    unsigned length{};
    for (unsigned i = 0; i < 32 && !length; ++i) {
        MUST(server.tick(now += 34));
        length = MUST(sender.receive(from, buffer));
        if (!length) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(from == address && length && length <= size && !server.captures);
    auto offer = MUST(Net::Packet<Net::transport::Challenge>::decode({buffer, length}));
    CHECK(offer.ticket && offer.session == request.session);
    request.ticket = offer.ticket;
    send();
    send();
    CHECK(server.metrics().peers == 1 && server.metrics().stale == 1 && server.captures == 1);
    CHECK(server.metrics().rejected == 3 && server.metrics().fragmentsSent > 1);
    MUST(server.tick(now + wire::timeoutMs));
    CHECK(!server.metrics().peers);
}

void snapshots() {
    // Malformed or stale packets must not modify the last applied state.
    wire::Client client(65);
    client.ticket = 1;
    client.session = 2;
    wire::Channel channel{schema, {}, 65, 30};
    unsigned calls{};
    auto apply = [&](Bytes state) -> Status {
        CHECK(state[64] == calls);
        ++calls;
        return {};
    };
    std::array<unsigned char, 65> frame{}, old{};
    unsigned char buffer[256];
    wire::Snapshot packet{schema, 1, 2, 1};
    auto full = MUST(wire::Patch::encode(packet, frame, {}, buffer));
    MUST(client.accept(channel, {buffer, full}, apply, 0));
    MUST(client.accept(channel, {buffer, full}, apply, 1));
    CHECK(calls == 1 && channel.metrics.stale == 1);
    packet = {schema + 1, 1, 2, 2};
    auto bad = MUST(wire::Patch::encode(packet, frame, {}, buffer));
    MUST(client.accept(channel, {buffer, bad}, apply, 2));
    CHECK(calls == 1 && channel.metrics.rejected == 1);
    // The rejected tick aliases tick 1 in the history ring. The following
    // valid delta must still find the original bytes.
    auto reject = [](Bytes bytes) -> Result<bool> { return bytes.front() <= 1; };
    packet = {schema, 1, 2, 17};
    frame.front() = 2;
    auto invalidBool = MUST(wire::Patch::encode(packet, frame, {}, buffer));
    MUST(client.accept(channel, {buffer, invalidBool}, reject, 3));
    CHECK(client.latest == 1 && channel.history.find(1).size() == frame.size());
    CHECK(channel.history.find(1).front() == 0 && channel.metrics.rejected == 2);
    frame.front() = 0;
    frame[64] = 1;
    packet = {schema, 1, 2, 2, 1};
    auto sparse = MUST(wire::Patch::encode(packet, frame, old, buffer));
    CHECK(sparse < full && packet.base == 1);
    buffer[sparse - 1] ^= 1;
    MUST(client.accept(channel, {buffer, sparse}, apply, 3));
    CHECK(calls == 1 && channel.metrics.rejected == 3);
    buffer[sparse - 1] ^= 1;
    MUST(client.accept(channel, {buffer, sparse}, apply, 4));
    CHECK(calls == 2 && channel.metrics.deltaUpdates == 1);
    packet.tick = 5;
    packet.base = 4;
    auto lost = MUST(wire::Patch::encode(packet, frame, old, buffer));
    MUST(client.accept(channel, {buffer, lost}, apply, 5));
    CHECK(calls == 2 && client.resync && channel.metrics.resyncs == 1);

    constexpr unsigned char invalid[] = {0xf0, 0xff};
    CHECK(!wire::Patch::apply(frame, old, invalid));
    constexpr unsigned char shortPatch[] = {1, 0xff};
    CHECK(!wire::Patch::apply(frame, old, shortPatch));
}

void patchBoundaries() {
    // Exercise the last partial block, mask byte boundaries and a full
    // predicted snapshot at the maximum supported size.
    std::vector<unsigned char> packet(wire::limit);
    for (unsigned n : {1u, 15u, 16u, 17u, 127u, 128u, 129u, 303u, wire::capacity - 1, wire::capacity}) {
        std::vector<unsigned char> base(n), current(n), output(n);
        for (unsigned stride : {1u, 2u, 7u, 8u, 9u, 43u, wire::capacity}) {
            std::ranges::fill(current, 0);
            for (unsigned pos = 0; pos < n; pos += 16 * stride) current[pos] = 42;
            current.back() = 22;
            wire::Snapshot header{schema, 1, 2, 2, 1};
            auto size = MUST(wire::Patch::encode(header, current, base, packet, 1, 7));
            auto encoded = Bytes(packet).first(size).subspan(FixedWriter::headerSize + 40);
            CHECK(wire::Patch::apply(output, header.base ? Bytes(base) : Bytes{}, encoded));
            CHECK(output == current);
            CHECK(!wire::Patch::apply(output, header.base ? Bytes(base) : Bytes{}, encoded.first(encoded.size() - 1)));
        }
    }
}

void capacity() {
    Replica server(1);
    std::vector<Replica> clients;
    for (unsigned i = 0; i <= SceneSession::maxClients; ++i) clients.emplace_back(1, server.port());
    for (unsigned now = 0; now < 500; now += 34) {
        for (auto& client : clients) MUST(client.tick(now));
        MUST(server.tick(now));
    }
    CHECK(server.metrics().peers == SceneSession::maxClients && server.metrics().rejected);
    Replica* waiting{};
    for (auto& client : clients) if (!client.applies) {
        CHECK(!waiting);
        waiting = &client;
    }
    CHECK(waiting);
    for (unsigned now = 6000; now < 6500; now += 34) {
        MUST(waiting->tick(now));
        MUST(server.tick(now));
    }
    CHECK(waiting->applies && server.metrics().peers == 1);
}

void replication() {
    constexpr auto size = SceneSession::maxBytes;
    Replica server(size), left(size, server.port()), right(size, server.port());
    unsigned now{};
    auto step = [&] {
        now += 34;
        MUST(left.tick(now));
        MUST(right.tick(now));
        MUST(server.tick(now));
    };
    std::fill(server.data.begin(), server.data.end(), 7);
    FrameProfiler profile;
    profile.record(true);
    for (unsigned i = 0; i < 30; ++i) {
        auto frame = profile.frame(left.host);
        step();
    }
    CHECK(profile.network().latest().peers == 1 && profile.latencyHistory().count);
    CHECK(server.metrics().peers == 2 && left.data == server.data && right.data == server.data);
    CHECK(server.captures <= 30 && server.metrics().deltaUpdates > server.captures);
    CHECK(left.metrics().fragmentsReceived > 1 && right.metrics().fragmentsReceived > 1);
    CHECK(!left.metrics().rejected && !right.metrics().rejected);

    // A failed application must not advance the client's acknowledged tick.
    left.reject = true;
    server.data.front() = 8;
    server.data.back() = 9;
    bool failed{};
    for (unsigned i = 0; i < 10 && !failed; ++i) {
        MUST(server.tick(now += 34));
        failed = !left.tick(now);
    }
    CHECK(failed);
    left.reject = false;
    for (unsigned i = 0; i < 10; ++i) step();
    CHECK(left.data == server.data && right.data == left.data);
    const auto sent = server.metrics().sentBytes;
    server.data[23] = 10;
    step();
    step();
    CHECK(server.metrics().sentBytes - sent < size && left.data == server.data);

    // Only the healthy peer keeps the server's rolling window advancing.
    left.host.networkSimulation.lossPercent = 100;
    server.data.front() = 11;
    for (unsigned i = 0; i < 40; ++i) step();
    CHECK(left.metrics().simulatedDrops && right.data == server.data);
    left.host.networkSimulation = {};
    for (unsigned i = 0; i < 20; ++i) step();
    CHECK(server.metrics().resyncs && left.data == server.data);
    server.host.networkSimulation = {.lagMs=80, .jitterMs=50, .lossPercent=15};
    server.data[24] = 17;
    for (unsigned i = 0; i < 50; ++i) step();
    server.host.networkSimulation = {};
    for (unsigned i = 0; i < 25; ++i) step();
    CHECK(server.metrics().delayed && server.metrics().simulatedDrops);
    CHECK(left.data == server.data && right.data == server.data);

    now += wire::timeoutMs;
    server.data.back() = 111;
    for (unsigned i = 0; i < 25; ++i) step();
    CHECK(left.metrics().reconnects && right.metrics().reconnects);
    CHECK(left.data == server.data && right.data == server.data && server.metrics().peers == 2);
}

void benchmark(bool dense) {
    using Clock = std::chrono::steady_clock;
    constexpr unsigned size = 1024, count = 10000, warmup = 100;
    Replica server(size), client(size, server.port());
    std::vector<double> samples(count);
    std::uint64_t before{};
    for (unsigned i = 0; i < count + warmup; ++i) {
        if (i == warmup) before = server.metrics().sentBytes;
        if (dense) std::fill(server.data.begin(), server.data.end(), static_cast<unsigned char>(i));
        else ++server.data[i % size];
        auto start = Clock::now();
        MUST(client.tick(i * 34));
        MUST(server.tick(i * 34));
        if (i >= warmup) samples[i - warmup] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    CHECK(client.applies >= count && server.metrics().peers == 1);
    std::sort(samples.begin(), samples.end());
    std::printf("SceneSession localhost, %u B, %s, %u ticks: p50 %.3f us, p95 %.3f us, server %.1f B/tick\n",
                size, dense ? "full" : "sparse", count, samples[count / 2], samples[count * 95 / 100],
                double(server.metrics().sentBytes - before) / count);
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--bench") {
        benchmark(true);
        benchmark(false);
        return 0;
    }
    schedule();
    snapshots();
    patchBoundaries();
    lifecycle();
    validation();
    capacity();
    replication();
}
