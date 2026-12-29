#include "Check.hpp"
#include "../src/examples/Multiplayer/Arena.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <chrono>
#include <thread>

using namespace Alpha::Engine;

int main(int, char** argv) {
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    Net::Datagram socket, left, right;
    for (auto* port : {&socket, &left, &right}) MUST(port->open(Net::Endpoint::loopback(0)));
    const auto host = MUST(socket.local());
    const Physics::Queries3D level(Arena::level);
    Arena::Game game{{level, Arena::runner::rig}};
    Arena::Match match{game};
    Arena::Server server;
    Arena::Client a(host, 11), b(host, 13);
    FrameProfiler profile;
    profile.record(true);
    unsigned ticket = 0;
    // Keep the test independent of ephemeral port allocation, delivery order
    // and the number of ticks the local networking stack needs to catch up.
    for (unsigned i = 1; i <= 180; ++i) {
        {
            auto frame = profile.frame(runtime);
            MUST(a.tick(runtime, left, game, {.movement={127}}, i * 16));
        }
        MUST(b.tick(runtime, right, game, {.movement={-127}}, i * 16));
        MUST(server.tick(runtime, socket, match, [&] { return ++ticket; }));
        if (a.acknowledged() >= 10 && b.acknowledged() >= 10 && a.latest()->count == 2 && b.latest()->count == 2)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(server.metrics().peers == 2);
    CHECK(a.acknowledged() >= 10 && b.acknowledged() >= 10);
    CHECK(a.latest()->owner != b.latest()->owner);
    CHECK(a.predicted().character.pose.position.x > 0 && b.predicted().character.pose.position.x < 0);
    CHECK(a.find(runtime, b.latest()->owner) && b.find(runtime, a.latest()->owner));
    const auto& counters = profile.network().latest();
    CHECK(counters.peers == 2 && counters.sentBytes == a.metrics().sentBytes);
    CHECK(counters.receivedBytes && counters.receivedBytes == a.metrics().receivedBytes);
    CHECK(profile.latencyHistory().count > 0);
}
