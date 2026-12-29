#include "Check.hpp"
#include "../src/examples/Multiplayer/Loopback.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <cmath>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;

namespace {
using Arena::Loopback::Mailbox;
using Arena::Loopback::Port;
using Host = Server<Character, 1, 4>;
using Guest = Client<Character, 1, 4, 2, 8>;

template<class T> void write(Mailbox& box, Endpoint from, const T& value) {
    box.from = from;
    box.size = MUST(Packet<T>::encode(value, box.bytes));
}
template<class T> T read(const Mailbox& box) {
    return MUST(Packet<T>::decode({box.bytes, box.size}));
}

void projection(Runtime& runtime, Character game) {
    using Fields = Projection<Character::State>;
    auto* player = MUST(game.spawn(runtime, 1));
    auto* motor = player->getComponent<Physics::CharacterMotor>();
    auto* animator = player->getComponent<Animator>();
    motor->speed = 3;
    animator->group = 42;
    animator->rig[0] = 'A';
    auto state = MUST(Fields::capture(*player));
    MUST(game.step(state, {127, 0, true}));
    CHECK(state.animation.clip == 3 && state.link.state == Animation::MotionLink::State::Jump);
    MUST(Fields::apply(*player, state));
    CHECK(motor->initialized && !motor->grounded && motor->verticalSpeed > 0 && motor->speed == 3);
    CHECK(animator->group == 42 && animator->rig[0] == 'A' && animator->clip == 3);
    Animation::Pose pose[2];
    CHECK(game.sample(state, pose) && pose[1].local.position.y > 0);
    for (unsigned i = 0; i < 90; ++i) MUST(game.step(state, {127}));
    CHECK(state.motor.grounded && state.animation.clip == 2);
    for (unsigned i = 0; i < 100; ++i) MUST(game.step(state, {127}));
    CHECK(state.pose.position.x < 9.7f && state.motor.hitWall && state.animation.clip == 0);
    MUST(player->removeComponent<Animator>());
    const auto x = player->transform().position.x;
    CHECK_ERROR(Fields::apply(*player, state));
    CHECK_ERROR(Fields::capture(*player));
    CHECK(player->transform().position.x == x);
    MUST(runtime.destroyObject(player->id()));
}

void rewind(Runtime& runtime, Character character) {
    Arena::Match match{{character}};
    auto* player = MUST(match.spawn(runtime, 8));
    auto* score = player->getComponent<Arena::Score>();
    Arena::Game::State first, second;
    second.character.pose.position.x = 1;
    Snapshot<Arena::Game::State, Arena::players> old{.tick = ~0u};
    CHECK(old.add(8, first) && old.add(42, second));
    match.record(old);
    old.tick = 0;
    old.entities[1].state.character.pose.position.x = 6;
    match.record(old);
    for (unsigned invalid : {0u, 10u, ~12u}) {
        match.action(*player, Arena::Game::Input{.tag = true, .view = invalid}, 2);
        CHECK(!score->points);
        score->cooldown = 0;
    }
    for (unsigned i = 0; i < 10; ++i)
        match.action(*player, Arena::Game::Input{.tag = true, .view = ~0u}, 2);
    CHECK(score->points == 1 && score->cooldown == 30);
    MUST(runtime.destroyObject(player->id()));

    History<float, 1, 2> history;
    Snapshot<float, 1> sample{.tick = ~0u};
    CHECK(sample.add(15, 1));
    history.push(sample);
    sample.tick = 1;
    sample.entities[0].state = 5;
    history.push(sample);
    CHECK(history.sample(0, sample.entities[0], [](float a, float b, float t) { return a + t * (b - a); }) == 3);
}

void session(Runtime& runtime, Character game) {
    const auto local = MUST(runtime.createObject("Unrelated"))->id();
    constexpr auto server = Endpoint::loopback(1), client = Endpoint::loopback(2);
    Host host;
    Guest guest(server, 42);
    Mailbox commands, snapshots;
    Port a{server, commands, snapshots}, b{client, snapshots, commands};
    unsigned serial{}, now{};
    auto dispatch = [&] {
        MUST(host.tick(runtime, a, game, [&] { return ++serial; }, 30));
    };
    auto predict = [&] {
        now += 16;
        MUST(guest.tick(runtime, b, game, {127}, now, 5));
    };
    predict();
    auto hello = commands;
    dispatch();
    CHECK(!host.metrics().peers && serial == 1 && snapshots.size < hello.size);
    snapshots.size = 0;
    predict();
    dispatch();
    CHECK(!host.metrics().peers && serial == 1);
    predict();
    auto valid = read<Host::Request>(commands);
    CHECK(valid.ticket && valid.count == 3);
    auto bad = valid;
    bad.inputs[2].x = -128;
    write(commands, client, bad);
    dispatch();
    CHECK(!host.metrics().peers && !snapshots.size);
    bad = valid;
    bad.first = 2;
    write(commands, client, bad);
    dispatch();
    CHECK(!host.metrics().peers);
    write(commands, client, valid);
    dispatch();
    CHECK(host.metrics().peers == 1);
    auto frame = read<Host::Update>(snapshots);
    CHECK(frame.ticket == valid.ticket && frame.ack == 1);
    FrameProfiler profiler;
    profiler.record(true);
    {
        auto capture = profiler.frame(runtime);
        predict();
    }
    CHECK(profiler.network().active() && profiler.network().latest().peers == 1);
    CHECK(guest.acknowledged() == 1 && guest.metrics().pending == 3);
    CHECK(guest.metrics().rttMs == 16 && guest.metrics().replayed == 2);
    const auto handle = guest.find(runtime, frame.owner)->id();
    // Reordered commands, lost updates and duplicate input must not
    // accelerate the simulation or overwrite previously admitted commands.
    auto resent = read<Host::Request>(commands);
    resent.inputs[0].x = -127;
    write(commands, client, resent);
    dispatch();
    auto next = read<Host::Update>(snapshots);
    CHECK(next.ack == 2 && next.entities[0].state.pose.position.x > frame.entities[0].state.pose.position.x);
    snapshots.size = 0;
    commands.size = 0;
    dispatch();
    CHECK(read<Host::Update>(snapshots).ack == 3);
    predict();
    CHECK(guest.acknowledged() == 3 && guest.metrics().gaps == 1);
    auto reject = [&](Endpoint from, const auto& invalid) {
        write(snapshots, from, invalid);
        commands.size = 0;
        predict();
        CHECK(guest.acknowledged() == 3 && guest.find(runtime, frame.owner)->id() == handle);
    };
    reject(server, next);
    next.tick += 5;
    next.ack = 4;
    reject(client, next);
    next.entities[0].state.pose.position.x = NAN;
    reject(server, next);
    next.entities[0].state.pose.position.x = 0;
    next.entities[0].state.animation.clip = ~0u;
    reject(server, next);
    CHECK(guest.metrics().rejected == 3 && guest.metrics().stale == 1);
    // Simulate an outage. A new epoch on the same port resumes the
    // original authority object, discards predictions and deletes replicas.
    commands.size = 0;
    predict();
    CHECK(guest.metrics().reconnects == 1 && !guest.latest() && !runtime.findObject(handle));
    dispatch();
    CHECK(host.metrics().reconnects == 1 && read<Host::Update>(snapshots).owner == frame.owner);
    predict();
    CHECK(guest.acknowledged() == 1 && guest.find(runtime, frame.owner)->id() != handle);
    write(commands, client, valid);
    dispatch();
    auto resumed = read<Host::Update>(snapshots);
    CHECK(resumed.session != frame.session && resumed.owner == frame.owner);
    write(snapshots, server, frame);
    predict();
    CHECK(guest.metrics().stale == 2 && runtime.findObject(local));
    // Let the authority expire the player completely. A fresh round trip
    // must allocate a different object and discard pre-timeout packets.
    commands.size = 0;
    for (unsigned i = 0; i < 31; ++i) { snapshots.size = 0; dispatch(); }
    CHECK(!host.metrics().peers);
    snapshots.size = 0;
    for (unsigned i = 0; i < 10; ++i) { predict(); dispatch(); }
    CHECK(guest.latest() && guest.latest()->owner != frame.owner && guest.acknowledged() > 0);
    CHECK(guest.metrics().reconnects == 2);
}
}

int main(int, char** argv) {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}, argv[0]));
    const Physics::Queries3D world(Arena::level);
    Character game{world, Arena::runner::rig};
    MUST(Arena::Loopback::run(runtime));
    projection(runtime, game);
    rewind(runtime, game);
    session(runtime, game);
}
