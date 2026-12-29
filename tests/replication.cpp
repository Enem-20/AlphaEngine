#include "Check.hpp"
#include <Alpha/Engine/Authority.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <cmath>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;
namespace {
using Server = Authority<float, int, 3>;
using Frame = Server::Update;
constexpr auto valid = [](int command) { return command >= -1 && command <= 1; };
constexpr auto state = [](float x) { return std::isfinite(x); };
constexpr auto step = [](float& x, int command) { x += command; };
constexpr auto spawn = [](auto& r, unsigned) { return r.createObject("Player"); };
constexpr auto project = [](GameObject& obj, float x) { obj.transform().position.x = x; };

void wire() {
    unsigned char bytes[Datagram::mtu]{};
    Frame frame{42, 44, 11, 1};
    CHECK(frame.add(1, 3) && frame.add(2, -4));
    CHECK(!frame.add(1, 5));
    unsigned size = MUST(Packet<Frame>::encode(frame, bytes));
    auto packet = std::span{bytes, size};
    CHECK(MUST(Packet<Frame>::decode(packet)).entities[1].state == -4);
    CHECK_ERROR(Packet<Server::Request>::decode(packet));
    CHECK_ERROR(Packet<Frame>::decode(packet.first(size - 1)));
    CHECK_ERROR(Packet<Frame>::encode(frame, packet.first(size - 1)));
    bytes[size-1] ^= 1;
    CHECK_ERROR(Packet<Frame>::decode(packet));
}

void latency(Runtime& r) {
    Server host;
    Prediction<float, int, 4> local;
    Endpoint endpoint = Endpoint::loopback(1000);
    CHECK(local.push(1, step));
    auto first = local.commands(42);
    // First packet lost. The subsequent one carries both commands.
    CHECK(local.push(-1, step));
    auto second = local.commands(42);
    CHECK(local.value() == 0 && local.pending() == 2);
    auto invalid = second;
    invalid.inputs[0] = 2;
    CHECK_ERROR(host.accept(r, endpoint, invalid, valid, spawn));
    invalid.count = 5;
    CHECK_ERROR(host.accept(r, endpoint, invalid, valid, spawn));
    MUST(host.accept(r, endpoint, second, valid, spawn));
    MUST(host.accept(r, endpoint, first, valid, spawn));
    MUST(host.accept(r, Endpoint::loopback(1001), first, valid, spawn));
    Frame frame{};
    auto tick = [&] {
        auto run = [](GameObject& obj, int cmd) { step(obj.transform().position.x, cmd); };
        auto pos = [](GameObject& obj) { return obj.transform().position.x; };
        auto publish = [&](Endpoint to, const Frame& snapshot) -> Status {
            if (to == endpoint) frame = snapshot;
            return {};
        };
        MUST(host.tick(r, 2, run, pos, publish));
    };
    tick();
    CHECK(frame.valid(state) && frame.count == 2 && frame.ack == 1 && *frame.find(frame.owner) == 1);
    CHECK_ERROR(host.accept(r, endpoint, first, valid, spawn));
    // Acknowledgement lost, too. Server consumes only the outstanding command.
    MUST(host.accept(r, endpoint, second, valid, spawn));
    CHECK(local.reconcile(4, frame.ack, step));
    CHECK(local.value() == 3 && local.pending() == 1);
    CHECK(!local.reconcile(0, 0, step) && !local.reconcile(0, 3, step));
    tick();
    CHECK(frame.ack == 2 && local.reconcile(*frame.find(frame.owner), frame.ack, step));
    CHECK(local.value() == 0 && !local.pending());
    CHECK(local.push(1, step));
    MUST(host.accept(r, endpoint, local.commands(42), valid, spawn));
    tick();
    CHECK(frame.count == 1 && frame.ack == 3);
    Prediction<float, int, 2> wrap(0, ~0u);
    CHECK(wrap.push(1, step) && wrap.push(-1, step) && !wrap.push(1, step));
    CHECK(wrap.commands(1).first == 0 && wrap.reconcile(1, 0, step));
    CHECK(wrap.value() == 0 && newer(0, ~0u) && !newer(~0u, 0));
}

void replicas(Runtime& r) {
    auto keep = MUST(r.createObject("Local"))->id();
    Replicas<float, 3> pool(42);
    Frame f{42, 1, 0, 7};
    CHECK(f.add(7, 4));
    auto apply = [&] { return pool.apply(r, f, state, spawn, project); };
    MUST(apply());
    const auto handle = pool.find(r, 7)->id();
    f.entities[0].state = 5;
    CHECK_ERROR(apply());
    ++f.tick;
    f.session = 4;
    CHECK_ERROR(apply());
    f.session = 42;
    CHECK(f.add(8, 6) && f.add(9, 0));
    f.entities[2].id = 8;
    CHECK_ERROR(apply());
    f.entities[2].id = 9;
    f.entities[2].state = NAN;
    CHECK_ERROR(apply());
    f.entities[2].state = 0;
    std::uint64_t staged{};
    auto refuse = [&](Runtime& game, unsigned id) -> Result<GameObject*> {
        if (id == 9) return fail("Spawn failed");
        auto* obj = MUST(spawn(game, id));
        staged = obj->id();
        return obj;
    };
    CHECK_ERROR(pool.apply(r, f, state, refuse, project));
    CHECK(staged && !r.findObject(staged) && r.findObject(handle)->transform().position.x == 4);
    MUST(apply());
    CHECK(pool.find(r, 7)->id() == handle && r.findObject(handle)->transform().position.x == 5);
    f = {42, 3};
    MUST(apply());
    CHECK(!pool.find(r, 7) && !r.findObject(handle) && r.findObject(keep));
}
}

int main(int, char** argv) {
    wire();
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, argv[0]));
    latency(game);
    replicas(game);
}
