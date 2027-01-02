#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/ScenePrediction.hpp>
#include <Alpha/Engine/SceneReplication.hpp>
#include <Alpha/Engine/SceneSession.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;

namespace {
static_assert(sizeof(SceneCommands) <= 64);
static_assert(sizeof(ScenePrediction) == sizeof(void*));

GameObject& actor(Runtime& runtime, unsigned player, unsigned id, float speed = 30) {
    auto& object = *MUST(runtime.createObject("Actor"));
    MUST(object.addComponent(NetworkIdentity{id, {}}));
    MUST(object.addComponent(NetworkTransform{}));
    MUST(object.addComponent(NetworkPrediction{player, speed}));
    return object;
}

void bindings(Runtime& runtime) {
    ScenePrediction plan, reordered, different;
    CHECK(!plan.enabled() && plan.schema(1234, 30) == 1234);
    auto& object = *MUST(runtime.createObject("Invalid"));
    MUST(plan.add(object, 1));
    MUST(object.addComponent(NetworkPrediction{}));
    CHECK_ERROR(plan.add(object, 1));
    MUST(object.addComponent(NetworkIdentity{}));
    CHECK_ERROR(plan.add(object, 1));
    MUST(object.addComponent(NetworkTransform{false}));
    CHECK_ERROR(plan.add(object, 1));
    object.getComponent<NetworkTransform>()->position = true;
    CHECK_ERROR(plan.add(object, 0));
    MUST(object.addComponent(NetworkPrefab{}));
    ScenePrediction dynamic;
    MUST(dynamic.add(object, 1));
    MUST(object.removeComponent<NetworkPrefab>());
    auto& config = *object.getComponent<NetworkPrediction>();
    config.player = 9;
    CHECK_ERROR(plan.add(object, 1));
    config.player = 0;
    CHECK_ERROR(plan.add(object, 1));
    config.player = 1;
    for (const auto speed : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                             std::numeric_limits<float>::quiet_NaN()}) {
        config.speed = speed;
        CHECK_ERROR(plan.add(object, 1));
    }
    CHECK(!plan.enabled());
    config.speed = 30;
    MUST(plan.add(object, 3));
    CHECK_ERROR(plan.add(actor(runtime, 1, 3), 3));
    MUST(plan.add(actor(runtime, 8, 4), 4));
    MUST(reordered.add(actor(runtime, 8, 4), 123));
    MUST(reordered.add(actor(runtime, 1, 3), 321));
    MUST(different.add(actor(runtime, 1, 3), 3));
    MUST(different.add(actor(runtime, 8, 4, 31), 4));
    CHECK(plan.enabled() && plan.schema(1234, 30) == reordered.schema(1234, 30));
    CHECK(plan.schema(1234, 30) != different.schema(1234, 30));
    CHECK(plan.schema(1234, 30) != plan.schema(1234, 60));
}

void replay(Runtime& runtime) {
    auto& source = actor(runtime, 1, 13);
    auto& remote = actor(runtime, 1, 13);
    auto& other = actor(runtime, 2, 14);
    auto& position = source.transform().position;
    auto& predicted = remote.transform().position;
    ScenePrediction server, client;
    MUST(server.add(source, 1));
    MUST(server.add(other, 2));
    MUST(client.add(remote, 1));
    Metrics metrics;
    SceneCommands batch;
    unsigned ack{};
    MUST(client.input({1, 0, 0}));
    MUST(client.predict(runtime, 0, 30, batch, metrics));
    CHECK(!batch.count && !metrics.pending);
    CHECK(client.accepts(1, 0) && !client.accepts(1, 1));
    MUST(client.reconcile(runtime, 1, 0, 30, metrics));
    CHECK(!client.accepts(2, 0) && !client.accepts(0, 0));
    CHECK_ERROR(client.predict(runtime, 2, 30, batch, metrics));
    CHECK_ERROR(client.input({2, 0, 0}));
    CHECK_ERROR(client.input({0, std::numeric_limits<float>::quiet_NaN(), 0}));
    CHECK_ERROR(client.input({0, 0, std::numeric_limits<float>::infinity()}));

    // Lose two requests, then deliver the third twice. Predicted motion is
    // immediate, authoritative motion is limited to one command per tick.
    for (unsigned tick = 1; tick <= 3; ++tick) {
        MUST(client.predict(runtime, 1, 30, batch, metrics));
        CHECK(predicted.x == tick && batch.count == tick && metrics.pending == tick);
        CHECK(position.x == 0);
    }
    std::array<unsigned char, 128> bytes{};
    const auto size = MUST(Packet<SceneCommands>::encode(batch, bytes));
    auto copy = MUST(Packet<SceneCommands>::decode({bytes.data(), size}));
    CHECK(server.accept(1, copy) && server.accept(1, copy));
    copy.inputs[0].x = 0;
    CHECK(!server.accept(1, copy));
    MUST(server.step(runtime, 1, 30, ack));
    CHECK(ack == 1 && position.x == 1 && other.transform().position.x == 0);
    CHECK(!client.accepts(1, 4));
    predicted = position;
    MUST(client.reconcile(runtime, 1, ack, 30, metrics));
    CHECK(metrics.pending == 2 && metrics.replayed == 2 && !metrics.corrections && predicted.x == 3);

    // An authority-side collision correction must survive replay of the
    // remaining unacknowledged command, including changes on other axes.
    MUST(server.step(runtime, 1, 30, ack));
    CHECK(ack == 2 && position.x == 2);
    position = {.5f, 4, 5};
    predicted = position;
    MUST(client.reconcile(runtime, 1, ack, 30, metrics));
    CHECK(predicted.x == 1.5f && predicted.y == 4 && predicted.z == 5);
    CHECK(metrics.pending == 1 && metrics.replayed == 3 && metrics.corrections == 1);
    CHECK_ERROR(client.reconcile(runtime, 1, 1, 30, metrics));
    MUST(server.step(runtime, 1, 30, ack));
    CHECK(server.accept(1, batch));
    MUST(server.step(runtime, 1, 30, ack));
    CHECK(ack == 3 && position.x == 1.5f);
    predicted = position;
    MUST(client.reconcile(runtime, 1, ack, 30, metrics));
    CHECK(!metrics.pending && metrics.corrections == 1);

    // Reset on reassignment drops both unprocessed authority inputs and the
    // old player history. Spectator slots cannot move another actor.
    server.reset(1);
    CHECK(server.accept(1, batch));
    server.reset(1);
    MUST(server.step(runtime, 1, 30, ack));
    CHECK(!ack && position.x == 1.5f);
    client.reset(0);
    MUST(client.reconcile(runtime, 4, 0, 30, metrics));
    MUST(client.predict(runtime, 4, 30, batch, metrics));
    CHECK(!batch.count && !metrics.pending && server.accept(4, batch));
    CHECK_ERROR(client.reconcile(runtime, 1, 0, 30, metrics));
    client.reset(0);
    MUST(client.reconcile(runtime, 1, 0, 30, metrics));
    MUST(client.input({1, 1, 1}));
    MUST(client.predict(runtime, 1, 30, batch, metrics));
    CHECK(batch.first == 1 && batch.count == 1 && batch.inputs[0].valid());
    CHECK(!server.accept(4, batch) && !server.accept(0, batch) && !server.accept(9, batch));
    CHECK(server.accept(1, batch));
    MUST(server.step(runtime, 1, 30, ack));
    const float length = std::sqrt((position.x - 1.5f) * (position.x - 1.5f) +
                                   (position.y - 4) * (position.y - 4) + (position.z - 5) * (position.z - 5));
    CHECK(length > .98f && length <= 1.f && position.z == predicted.z);
    MUST(runtime.destroyObject(remote.id()));
    CHECK_ERROR(client.predict(runtime, 1, 30, batch, metrics));
    CHECK_ERROR(client.reconcile(runtime, 1, 0, 30, metrics));
}

void heldAndChanging(Runtime& runtime) {
    auto& authority = actor(runtime, 1, 9, 17.625f);
    auto& replica = actor(runtime, 1, 9, 17.625f);
    ScenePrediction server, client;
    MUST(server.add(authority, 9));
    MUST(client.add(replica, 9));
    auto& position = authority.transform().position;
    auto& predicted = replica.transform().position;
    Metrics metrics;
    SceneInputs batch;
    for (unsigned rate : {37u, 61u}) {
        client.reset(0);
        server.reset(1);
        position = predicted = {65536.f, -4096.f, .09375f};
        MUST(client.reconcile(runtime, 1, 0, rate, metrics));
        // The rounding of each step matters at this magnitude. Keep nine
        // inputs outstanding through a ring wrap and a direction reversal.
        constexpr unsigned lag = 9;
        unsigned ack{};
        for (unsigned i = 0; i < 210; ++i) {
            Vec3 direction = i < 100 ? Vec3{.73f, -.41f, .28f} : Vec3{-.19f, .07f, -.63f};
            if (i >= 170) direction.x = i % 2 ? .2f : -.17f;
            MUST(client.input(9, direction));
            MUST(client.predict(runtime, 1, rate, batch, metrics));
            if (i < lag) continue;
            CHECK(server.accept(1, batch));
            MUST(server.step(runtime, 1, rate, ack));
            const auto before = predicted;
            // The next input may arrive before the last snapshot.
            if (i == 130) MUST(client.input({}));
            predicted = position;
            MUST(client.reconcile(runtime, 1, ack, rate, metrics));
            CHECK(predicted.x == before.x && predicted.y == before.y && predicted.z == before.z);
            CHECK(metrics.pending == lag && !metrics.corrections);
        }
        for (unsigned i = 0; i < lag; ++i) MUST(server.step(runtime, 1, rate, ack));
        CHECK(ack == 210 && predicted.x == position.x && predicted.y == position.y && predicted.z == position.z);
    }
}

void bounded(Runtime& runtime) {
    ScenePrediction plan;
    auto& object = actor(runtime, 1, 11);
    MUST(plan.add(object, 1));
    SceneCommands bad{1, 2};
    bad.networkId = 11;
    bad.inputs[0].x = 127;
    bad.inputs[1] = {127, 127, 0};
    CHECK(!plan.accept(1, bad));
    bad.inputs[1] = {-128, 0, 0};
    CHECK(!plan.accept(1, bad));
    bad.count = 17;
    CHECK(!plan.accept(1, bad));
    bad = {2, 1};
    bad.networkId = 11;
    CHECK(!plan.accept(1, bad));
    unsigned ack{};
    MUST(plan.step(runtime, 1, 30, ack));
    CHECK(!ack && !object.transform().position.x);
    CHECK_ERROR(plan.step(runtime, 1, 0, ack));
    CHECK_ERROR(plan.step(runtime, 1, 121, ack));
    Metrics metrics;
    MUST(plan.reconcile(runtime, 1, 0, 30, metrics));
    MUST(plan.input({0, -1, 0}));
    SceneCommands batch;
    for (unsigned i = 0; i < 128; ++i) MUST(plan.predict(runtime, 1, 30, batch, metrics));
    CHECK(metrics.pending == 64 && batch.count == 16 && batch.first == 1);
    CHECK(object.transform().position.y == -64);
    CHECK(plan.accepts(1, 64) && !plan.accepts(1, 65));
}

struct Velocity {
    float vx{};
#if !ALPHA_HAS_STATIC_REFLECTION
    static constexpr void networkFields(auto visit) { visit.template operator()<&Velocity::vx>("vx"); }
#endif
};

Status accelerate(GameObject& object, Vec3 direction, float speed, float dt) {
    auto* velocity = object.getComponent<Velocity>();
    if (!velocity) return fail("Missing velocity");
    velocity->vx += direction.x * speed * dt;
    object.transform().position.x += velocity->vx;
    object.transform().rotation.y += direction.y;
    return {};
}

void multiple(Runtime& runtime) {
    ScenePrediction authority, client;
    SceneReplication source, copies;
    auto bind = [&](auto& prediction, auto& plan, unsigned id, unsigned player) {
        auto& object = actor(runtime, player, id);
        object.getComponent<NetworkIdentity>()->fields = "Velocity.vx";
        MUST(object.addComponent(Velocity{}));
        MUST(plan.add(object, 0, [](auto& fields) { fields.template component<Velocity>("Velocity"); }));
        MUST(prediction.add(object, 0));
        return &object;
    };
    auto* first = bind(authority, source, 11, 1);
    auto* second = bind(authority, source, 22, 1);
    bind(authority, source, 33, 2);
    bind(client, copies, 33, 2);
    auto* b = bind(client, copies, 22, 1);
    auto* a = bind(client, copies, 11, 1);
    MUST(source.finalize());
    MUST(copies.finalize());
    CHECK_ERROR(client.simulator(0, accelerate));
    CHECK_ERROR(client.simulator(123, nullptr));
    MUST(client.simulator(123, accelerate));
    CHECK(authority.schema(source.schema(), 30) != client.schema(copies.schema(), 30));
    MUST(authority.simulator(123, accelerate));
    CHECK(authority.schema(source.schema(), 30) == client.schema(copies.schema(), 30));
    std::vector<unsigned char> state(source.bytes());
    SceneInputs inputs;
    Metrics metrics;
    MUST(client.reconcile(runtime, 1, 0, 30, metrics));
    CHECK_ERROR(client.input(33, {1, 0, 0}));
    CHECK_ERROR(client.input(0, {}));
    CHECK_ERROR(client.input(11, {12, 0, 0}));
    MUST(client.input({1, 0, 0}));
    MUST(client.input(22, {0, 1, 0}));
    for (unsigned i = 0; i < 3; ++i) MUST(client.predict(runtime, 1, 30, inputs, metrics));
    CHECK(inputs.actors.size() == 2 && inputs.count == 3);
    CHECK(a->transform().position.x == 6 && b->transform().rotation.y == 3);
    auto bad = inputs;
    bad.actors.back().networkId = 33;
    CHECK(!authority.accept(1, bad));
    bad.actors.back().networkId = 11;
    CHECK(!authority.accept(1, bad));
    unsigned ack{};
    MUST(authority.step(runtime, 1, 30, ack));
    CHECK(!ack && first->transform().position.x == 0);
    CHECK(authority.accept(1, inputs));
    MUST(authority.step(runtime, 1, 30, ack));
    CHECK(ack == 1 && first->transform().position.x == 1 && second->transform().rotation.y == 1);
    // Correct reflected velocity and replay the two pending accelerations.
    first->getComponent<Velocity>()->vx = 5;
    MUST(source.capture(runtime, state));
    MUST(copies.apply(runtime, state));
    MUST(client.reconcile(runtime, 1, ack, 30, metrics));
    CHECK(a->transform().position.x == 14 && a->getComponent<Velocity>()->vx == 7);
    CHECK(metrics.corrections == 1 && metrics.replayed == 2 && b->transform().rotation.y == 3);
    MUST(authority.step(runtime, 1, 30, ack));
    MUST(authority.step(runtime, 1, 30, ack));
    CHECK(ack == 3 && first->transform().position.x == a->transform().position.x);
    CHECK(second->transform().rotation.y == b->transform().rotation.y);
}

struct Fleet {
    SceneSession session;
    SceneReplication plan;
    ScenePrediction prediction;

    Fleet(Runtime& runtime, const SceneCredentials& keys, unsigned port) {
        auto& prefab = actor(runtime, 1, 1000);
        MUST(prefab.addComponent(NetworkPrefab{160}));
        auto& child = actor(runtime, 1, 1001);
        MUST(plan.add(prefab, 1000));
        MUST(plan.add(child, 1001, [](auto&) {}, 1000));
        MUST(prediction.add(prefab, 1000));
        MUST(prediction.add(child, 1001, 1000));
        MUST(plan.finalize());
        NetworkSession config{.role=port ? 2u : 1u, .port=port, .secure=SceneCredentials::available()};
        MUST(session.open(config, prediction.schema(plan.schema(), config.tickRate), plan.bytes(), nullptr, &keys));
    }
    void tick(Runtime& runtime, unsigned now) {
        MUST(prediction.sync(plan));
        auto apply = [&](auto in) {
            MUST(plan.apply(runtime, in));
            return prediction.sync(plan);
        };
        MUST(session.tick(runtime, [&](auto out) { return plan.capture(runtime, out); }, apply, prediction, now));
    }
};

void generations(Runtime& runtime) {
    SceneCredentials keys;
    if (SceneCredentials::available()) {
        std::array<unsigned char, 32> key{};
        MUST(SceneCredentials::generate(key));
        MUST(keys.set(1, key));
    }
    Fleet server(runtime, keys, 0), client(runtime, keys, MUST(server.session.local()).port);
    unsigned now{};
    auto tick = [&] {
        client.tick(runtime, now);
        server.tick(runtime, now);
        now += 34;
    };
    for (unsigned i = 0; i < 6; ++i) tick();
    CHECK(client.session.player() == 1);
    auto spawn = [&] { return MUST(server.plan.spawn(runtime, 1000))->getComponent<NetworkIdentity>()->networkId; };
    unsigned retiring = spawn(), surviving = spawn();
    for (unsigned i = 2; i < 160; ++i) spawn();
    for (unsigned i = 0; i < 6; ++i) tick();
    CHECK(client.plan.find(runtime, retiring) && client.plan.find(runtime, surviving));
    unsigned child{};
    client.plan.eachReplica([&](unsigned prefab, unsigned id, auto objectId) {
        if (prefab == 1001 && runtime.findObject(objectId)->template getComponent<NetworkReplica>()->rootId == surviving)
            child = id;
    });
    CHECK(child);
    MUST(client.prediction.input(retiring, {1, 0, 0}));
    MUST(client.prediction.input(surviving, {0, 1, 0}));
    MUST(client.prediction.input(child, {0, 0, -1}));
    client.tick(runtime, now);
    CHECK(client.plan.find(runtime, retiring)->transform().position.x == 1);
    MUST(server.plan.despawn(runtime, retiring));
    const auto replacement = spawn();
    CHECK(replacement != retiring);
    server.tick(runtime, now);
    now += 34;
    for (unsigned i = 0; i < 12; ++i) tick();
    CHECK(!client.plan.find(runtime, retiring));
    CHECK_ERROR(client.prediction.input(retiring, {1, 0, 0}));
    CHECK(server.plan.find(runtime, replacement)->transform().position.x == 0);
    CHECK(client.plan.find(runtime, replacement)->transform().position.x == 0);
    CHECK(server.plan.find(runtime, surviving)->transform().position.y > 1);
    CHECK(server.plan.find(runtime, child)->transform().position.z < -1);
    CHECK(client.session.metrics().fragmentsSent && server.session.metrics().fragmentsReceived);
    CHECK(!server.session.metrics().rejected);
    MUST(server.plan.clearReplicas(runtime));
    for (unsigned i = 0; i < 4; ++i) tick();
    CHECK(!client.plan.find(runtime, replacement) && !client.session.metrics().pending);
}

struct Peer {
    SceneSession session;
    SceneReplication plan;
    ScenePrediction prediction;
    GameObject& first;
    GameObject& second;

    Peer(Runtime& runtime, const SceneCredentials& keys, unsigned port = 0, unsigned player = 1)
        : first(actor(runtime, 1, 11)), second(actor(runtime, 2, 22)) {
        for (auto* object : {&first, &second}) {
            MUST(plan.add(*object, 0));
            MUST(prediction.add(*object, 0));
        }
        MUST(plan.finalize());
        NetworkSession config{.role=port ? 2u : 1u, .port=port, .secure=true, .player=player};
        MUST(session.open(config, prediction.schema(plan.schema(), config.tickRate), plan.bytes(), nullptr, &keys));
        CHECK(session.secure());
    }
    void tick(Runtime& runtime, unsigned now) {
        MUST(session.tick(runtime, [&](auto out) { return plan.capture(runtime, out); },
                          [&](auto in) { return plan.receive(runtime, in); }, prediction, now));
    }
};

void ownership(Runtime& runtime) {
    // The second player connects first. Each credential identifies the actor
    // that the authoritative simulator can move.
    SceneCredentials both, one, two;
    std::array<unsigned char, 32> key{};
    MUST(SceneCredentials::generate(key));
    MUST(both.set(1, key));
    MUST(one.set(1, key));
    MUST(SceneCredentials::generate(key));
    MUST(both.set(2, key));
    MUST(two.set(2, key));
    Peer host(runtime, both);
    const auto port = MUST(host.session.local()).port;
    Peer b(runtime, two, port, 2);
    unsigned now{};
    auto step = [&](Peer* first, Peer* second) {
        now += 34;
        if (first) first->tick(runtime, now);
        if (second) second->tick(runtime, now);
        host.tick(runtime, now);
    };
    MUST(b.prediction.input({0, 0, 1}));
    for (unsigned i = 0; i < 10; ++i) step(nullptr, &b);
    CHECK(b.session.player() == 2 && host.session.metrics().peers == 1);
    CHECK(host.first.transform().position.z == 0 && host.second.transform().position.z > 0);

    Peer a(runtime, one, port, 1);
    MUST(a.prediction.input({1, 0, 0}));
    for (unsigned i = 0; i < 10; ++i) step(&a, &b);
    CHECK(a.session.player() == 1 && host.session.metrics().peers == 2);
    CHECK(host.first.transform().position.x > 0 && host.second.transform().position.x == 0);
    CHECK(host.first.transform().position.z == 0 && host.second.transform().position.z > 0);
    auto& authority = host.second.transform().position;
    authority.y = 42;
    const auto corrections = b.session.metrics().corrections;
    for (unsigned i = 0; i < 4; ++i) step(&a, &b);
    CHECK(b.session.metrics().corrections > corrections);
    CHECK(b.second.transform().position.y == 42 && a.second.transform().position.y == 42);

    // Let one endpoint expire while the other keeps receiving snapshots.
    // Old inputs cannot be replayed into the new connection.
    MUST(b.prediction.input({}));
    for (unsigned i = 0; i < 160; ++i) step(&a, nullptr);
    CHECK(host.session.metrics().peers == 1);
    const float stopped = authority.z;
    for (unsigned i = 0; i < 10; ++i) step(&a, &b);
    CHECK(b.session.metrics().reconnects && b.session.player() == 2 && host.session.metrics().peers == 2);
    CHECK(authority.z == stopped && b.second.transform().position.z == stopped);
    MUST(b.prediction.input({0, 0, -1}));
    for (unsigned i = 0; i < 4; ++i) step(&a, &b);
    CHECK(authority.z < stopped && host.first.transform().position.z == 0);
}

template<class Batch>
void bench(Runtime& runtime, const char* api) {
    ScenePrediction client, server;
    auto& host = actor(runtime, 1, 1);
    auto& replica = actor(runtime, 1, 1);
    MUST(server.add(host, 1));
    MUST(client.add(replica, 1));
    Metrics metrics;
    MUST(client.reconcile(runtime, 1, 0, 30, metrics));
    MUST(client.input({1, 0, 0}));
    Batch batch;
    unsigned ack{};
    constexpr unsigned ticks = 10000;
    std::array<double, 21> times{};
    for (unsigned i = 0; i < 4; ++i) MUST(client.predict(runtime, 1, 30, batch, metrics));
    for (auto& time : times) {
        const auto start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < ticks; ++i) {
            MUST(client.predict(runtime, 1, 30, batch, metrics));
            CHECK(server.accept(1, batch));
            MUST(server.step(runtime, 1, 30, ack));
            replica.transform().position = host.transform().position;
            MUST(client.reconcile(runtime, 1, ack, 30, metrics));
        }
        time = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / ticks;
    }
    CHECK(!metrics.corrections && metrics.pending == 4 && metrics.replayed == ticks * 4 * times.size());
    CHECK(host.transform().position.x == ticks * times.size());
    CHECK(replica.transform().position.x == host.transform().position.x + 4);
    std::ranges::sort(times);
    std::printf("ScenePrediction client + server (%s), 4 replays/tick, median %.1f ns/tick\n",
                api, times[times.size() / 2]);
}
}

int main(int argc, char** argv) {
    Config config{};
    config.workers = 1;
    config.headless = true;
    auto runtime = MUST(Runtime::create(config, argv[0]));
    bindings(runtime);
    replay(runtime);
    heldAndChanging(runtime);
    bounded(runtime);
    multiple(runtime);
    generations(runtime);
    if (SceneCredentials::available()) ownership(runtime);
    if (argc > 1 && std::string_view(argv[1]) == "--bench") {
        bench<SceneCommands>(runtime, "SceneCommands");
        bench<SceneInputs>(runtime, "SceneInputs");
    }
}
