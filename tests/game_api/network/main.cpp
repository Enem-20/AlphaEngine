#include "../../Check.hpp"
#include <GameSystems.hpp>
#include <Alpha/Engine/Animator.hpp>
#include <array>
#include <chrono>
#include <thread>

using namespace Alpha::Engine;
using Gameplay::Components::Health;

namespace {
struct Pair {
    Gameplay::Scenes host, peer;
    Runtime& game;

    void connect(const char* name) {
        host.networkOverride(NetworkSession{.role=1, .port=0, .tickRate=120});
        MUST(host.load(game, name));
        const auto port = MUST(host.network().local()).port;
        peer.networkOverride(NetworkSession{.role=2, .port=port, .tickRate=120});
        MUST(peer.load(game, name));
    }
    void pump(auto done, bool withServer = true) {
        using namespace std::chrono;
        const auto deadline = steady_clock::now() + seconds(2);
        while (!done()) {
            CHECK(steady_clock::now() < deadline);
            MUST(peer.updateNetwork(game));
            if (withServer) MUST(host.updateNetwork(game));
            std::this_thread::sleep_for(milliseconds(1));
        }
    }
    void close() {
        MUST(host.load(game, "Local"));
        MUST(peer.load(game, "Local"));
    }
};

unsigned networkId(GameObject* actor) {
    CHECK(actor && actor->getComponent<NetworkIdentity>());
    return actor->getComponent<NetworkIdentity>()->networkId;
}

void hierarchy(Runtime& game) {
    Pair pair{{}, {}, game};
    auto& host = pair.host;
    auto& peer = pair.peer;
    auto simulate = [](GameObject& object, Vec3 axis, float speed, float dt) -> Status {
        // A custom movement rule whose prediction differs from the default.
        object.transform().position.y += axis.x * speed * dt;
        return {};
    };
    CHECK_ERROR(host.networkSimulation(0, simulate));
    MUST(host.networkSimulation(3, simulate));
    MUST(peer.networkSimulation(3, simulate));
    pair.connect("Hierarchy");
    for (unsigned i = 0; i < 3; ++i) CHECK(!host.object(game, i)->active());
    auto* root = MUST(host.spawnReplica(game, 61));
    const unsigned first = networkId(root);
    auto* other = MUST(host.spawnReplica(game, 61));
    const unsigned second = networkId(other);
    auto* branch = host.replica(game, first, 62);
    auto* tip = host.replica(game, first, 53);
    CHECK(branch && tip && host.replica(game, networkId(tip), 61) == root);
    CHECK(!host.replica(game, first, 54));
    CHECK(host.objectCount() == 11 && host.parent(6) == 5 && host.parent(7) == 6);
    CHECK(host.spriteClip(7) && host.spriteClip(7)->count == 2 && !host.spriteClip(6));
    const auto before = game.draw().commandCount();
    MUST(host.draw(game));
    CHECK(game.draw().commandCount() == before + 2);
    branch->getComponent<Health>()->hp = 22;
    root->transform().position.x += 10;
    host.sync(game);
    CHECK(branch->transform().position.x == 17 && tip->transform().position.x == 19);
    pair.pump([&] { return peer.replica(game, first) && peer.replica(game, second); });
    auto* remote = peer.replica(game, first);
    auto* remoteBranch = peer.replica(game, first, 62);
    auto* remoteTip = peer.replica(game, first, 53);
    CHECK(remoteBranch && remoteTip && remoteBranch->getComponent<Health>()->hp == 22);
    CHECK(remoteBranch->transform().position.x == 17 && remoteTip->transform().position.x == 19);
    MUST(peer.networkInput(first, {1, 0, 0}));
    MUST(peer.networkInput(54, {-1, 0, 0}));
    pair.pump([&] { return remote->transform().position.y > 0; }, false);
    CHECK(root->transform().position.y == 0 && peer.object(game, 3)->transform().position.y < 0);
    CHECK(remoteTip->transform().position.y == remote->transform().position.y);
    MUST(peer.networkInput({}));
    pair.pump([&] { return root->transform().position.y > 0 && host.object(game, 3)->transform().position.y < 0; });
    CHECK(other->transform().position.y == 0 && peer.replica(game, second)->transform().position.y == 0);
    CHECK(tip->transform().position.y == root->transform().position.y);
    const auto child = remoteTip->id();
    MUST(host.despawnReplica(game, first));
    pair.pump([&] { return !peer.replica(game, first); });
    CHECK(!game.findObject(child) && peer.replica(game, second, 53));
    CHECK_ERROR(peer.networkInput(first, {1, 0, 0}));
    pair.close();
}

#if ALPHA_SCENE_UI
void panels(Runtime& game) {
    Pair pair{{}, {}, game};
    auto& host = pair.host;
    auto& peer = pair.peer;
    const auto initial = game.ui().size();
    pair.connect("Panels");
    CHECK(game.ui().size() == initial);
    CHECK_ERROR(host.spawnReplica(game, 43));
    CHECK(game.ui().size() == initial && host.objectCount() == 5);
    auto first = networkId(MUST(host.spawnReplica(game, 41)));
    auto second = networkId(MUST(host.spawnReplica(game, 41)));
    CHECK(game.ui().size() == initial + 4);
    pair.pump([&] { return peer.replica(game, second, 42); });
    CHECK(game.ui().size() == initial + 8);
    MUST(game.tick(.01f));
    for (auto* scene : {&host, &peer}) {
        CHECK(scene->object(game, 1)->transform().position.z == 0);
        CHECK(scene->replica(game, first, 42)->transform().position.z == 1);
        CHECK(scene->replica(game, second, 42)->transform().position.z == 1);
    }
    MUST(host.despawnReplica(game, first));
    CHECK(game.ui().size() == initial + 6);
    pair.pump([&] { return !peer.replica(game, first); });
    CHECK(game.ui().size() == initial + 4);
    pair.close();
    CHECK(game.ui().size() == initial);
}
#endif

void dynamicSession(Runtime& game, bool secure) {
    Net::SceneCredentials credentials;
    if (secure) {
        std::array<unsigned char, 32> key{};
        MUST(Net::SceneCredentials::generate(key));
        MUST(credentials.set(1, key));
    }
    Gameplay::Scenes host, peer;
    Gameplay::GameSystems::Pipeline server, client;
    server.bind(host);
    client.bind(peer);
    if (secure) {
        host.networkCredentials(&credentials);
        peer.networkCredentials(&credentials);
    }
    host.networkOverride(NetworkSession{.role=1, .port=0, .tickRate=120, .secure=secure});
    MUST(host.load(game, "Dynamic"));
    CHECK(host.network().secure() == secure);
    const auto endpoint = MUST(host.network().local());
    CHECK(!host.object(game, 0)->active());
    CHECK_ERROR(host.spawnReplica(game, 51));
    CHECK_ERROR(host.networkInput({1, 0, 0}));
    auto* original = MUST(host.spawnReplica(game, 50));
    CHECK(original->active() && original->getComponent<Health>()->hp == 30);
    CHECK(original->getComponent<Rectangle>()->width == 14);
    original->getComponent<Health>()->hp = 11;
    original->getComponent<Health>()->local = 71;
    original->transform().position.x = 23;
    const auto id = original->getComponent<NetworkIdentity>()->networkId;
    CHECK(id && host.replica(game, id) == original);
    CHECK_ERROR(host.spawnReplica(game, 50));
    peer.networkOverride(NetworkSession{.role=2, .port=endpoint.port, .tickRate=120, .secure=secure});
    MUST(peer.load(game, "Dynamic"));
    CHECK(peer.network().secure() == secure);
    if (secure) {
        // An incomplete credential replacement must not tear down the old session.
        Net::SceneCredentials empty;
        host.networkCredentials(&empty);
        CHECK_ERROR(host.load(game, "Dynamic"));
        host.networkCredentials(&credentials);
        CHECK(host.network().secure() && MUST(host.network().local()) == endpoint);
        CHECK(host.replica(game, id) == original);
    }
    CHECK_ERROR(peer.spawnReplica(game, 50));
    CHECK_ERROR(peer.networkInput({2, 0, 0}));
    auto pump = [&](auto done, bool withServer = true) {
        using namespace std::chrono;
        const auto deadline = steady_clock::now() + seconds(2);
        while (!done()) {
            CHECK(steady_clock::now() < deadline);
            MUST(client.update(game, peer, .01f, GameInput{}));
            if (withServer) MUST(server.update(game, host, .01f, GameInput{}));
            std::this_thread::sleep_for(milliseconds(1));
        }
    };
    pump([&] { return peer.replica(game, id); });
    CHECK(peer.network().player() == 1);
    auto* remote = peer.replica(game, id);
    CHECK(remote->getComponent<Health>()->hp == 11 && remote->getComponent<Health>()->local == 0);
    CHECK(remote->getComponent<Rectangle>()->height == 21 && remote->transform().position.x == 23);
    CHECK_ERROR(peer.despawnReplica(game, id));

    // Withhold the server update. Prediction must move locally first.
    auto& predicted = peer.object(game, 1)->transform().position;
    auto& authority = host.object(game, 1)->transform().position;
    const float start = authority.x;
    MUST(peer.networkInput({1, 0, 0}));
    pump([&] { return predicted.x > start; }, false);
    CHECK(authority.x == start);
    MUST(peer.networkInput({}));
    pump([&] { return authority.x > start && predicted.x == authority.x; });
    authority.x += 10.f;
    pump([&] { return predicted.x == authority.x; });
    CHECK(peer.network().metrics().corrections);

    const auto stale = remote->id();
    MUST(host.despawnReplica(game, id));
    auto* next = MUST(host.spawnReplica(game, 50));
    const auto replacement = next->getComponent<NetworkIdentity>()->networkId;
    CHECK(replacement && replacement != id);
    pump([&] { return peer.replica(game, replacement); });
    CHECK(!game.findObject(stale) && !peer.replica(game, id));
    MUST(host.despawnReplica(game, replacement));
    pump([&] { return !peer.replica(game, replacement); });
    auto* last = MUST(host.spawnReplica(game, 50));
    const auto finalId = last->getComponent<NetworkIdentity>()->networkId;
    pump([&] { return peer.replica(game, finalId); });
    const auto localObject = last->id(), remoteObject = peer.replica(game, finalId)->id();
    CHECK_ERROR(host.load(game, "InvalidPrefab"));
    CHECK(host.replica(game, finalId) == last);
    MUST(peer.load(game, "Local"));
    MUST(host.load(game, "Local"));
    CHECK(!game.findObject(localObject) && !game.findObject(remoteObject));
}
}

int main(int, char** argv) {
    auto game = MUST(Runtime::create({.workers=1, .silent=true, .headless=true}, argv[0]));
    Gameplay::Scenes host, peer;
    constexpr auto actorRef = Gameplay::Layout::sceneObject("Host", 42);
    constexpr auto localRef = Gameplay::Layout::sceneObject("Local", 1);
    static_assert(actorRef && localRef && actorRef.slot == 0 && localRef.slot == 0);
    static_assert(!Gameplay::Layout::sceneObject("Unknown", 42));
    static_assert(!Gameplay::Layout::sceneObject("Host", 43));
    CHECK(!actorRef.get(game, host));
    Gameplay::GameSystems::Pipeline server, client;
    server.bind(host);
    client.bind(peer);
    MUST(host.start(game));
    CHECK(host.network().active() && host.currentLevel().sourceIds[0] == 42);
    const auto endpoint = MUST(host.network().local());
    CHECK(endpoint.port);
    const auto revision = host.revision();
    for (auto name : {"Duplicate", "TwoSessions", "MissingField", "InvalidPrediction", "InvalidPrefab"}) {
        CHECK_ERROR(host.load(game, name));
        CHECK(host.revision() == revision && MUST(host.network().local()) == endpoint);
    }
    // Reject after the candidate session has borrowed the active socket.
    host.prepareWith([](const Gameplay::Scenes::Pending&, Gameplay::Scenes::BodyBudget&) -> Status {
        return fail("Reject staged level");
    });
    CHECK_ERROR(host.load(game, "Host"));
    CHECK(host.revision() == revision && MUST(host.network().local()) == endpoint);
    server.bind(host);
    // A successful replacement must also keep the bound socket.
    MUST(host.load(game, "Host"));
    CHECK(MUST(host.network().local()) == endpoint);

    peer.networkOverride(NetworkSession{.role=2, .port=endpoint.port, .tickRate=120});
    MUST(peer.load(game, "Peer"));
    CHECK(peer.network().active());
    auto* actor = host.object(game, 0);
    auto* replica = peer.object(game, 1);
    CHECK(actor && replica && actor->id() != replica->id());
    CHECK(actor->getComponent<Health>()->hp == 55);
    CHECK(actorRef.get(game, host) == actor && !actorRef.get(game, peer));
    const auto ally = actor->getComponent<Health>()->ally;
    CHECK(ally.get(game, host) == actor->getComponent<Health>() && !ally.get(game, peer));
    CHECK(!ComponentRef<Health>{7}.get(game, host));
    const auto target = actor->getComponent<Health>()->target;
    static_assert(sizeof(ObjectRef) == sizeof(unsigned));
    CHECK(target.id == 7 && target.get(game, host) == host.object(game, 1));
    const auto* split = target.get(game, host)->getComponent<SplitScreen>();
    CHECK(split && !split->enabled && split->firstCamera.get(game, host) == actor);
    CHECK(target.get(game, peer) == peer.object(game, 0));
    CHECK(!ObjectRef{}.get(game, host) && !ObjectRef{91}.get(game, host));
    CHECK(!replica->getComponent<Health>()->target);
    actor->transform().position.x = 19;
    actor->transform().rotation.z = 17;
    actor->getComponent<Health>()->local = 93;
    actor->getComponent<Animator>()->clip = 7;
    actor->getComponent<Animator>()->speed = 3;
    auto receive = [&](int hp) {
        using namespace std::chrono;
        const auto deadline = steady_clock::now() + seconds(3);
        while (replica->getComponent<Health>()->hp != hp) {
            CHECK(steady_clock::now() < deadline);
            MUST(client.update(game, peer, .01f, GameInput{}));
            MUST(server.update(game, host, .01f, GameInput{}));
            std::this_thread::sleep_for(milliseconds(1));
        }
    };
    receive(55);
    CHECK(replica->transform().position.x == 19 && replica->transform().rotation.z == 0);
    CHECK(replica->getComponent<Animator>()->clip == 7 && replica->getComponent<Animator>()->speed == 1);
    CHECK(replica->getComponent<Health>()->local == 0);
    CHECK(peer.network().metrics().fullUpdates && host.network().metrics().peers == 1);
    actor->getComponent<Health>()->hp = 11;
    receive(11);
    CHECK(peer.network().metrics().deltaUpdates);

    MUST(peer.load(game, "Local"));
    CHECK(!peer.network().active() && !peer.currentLevel().sourceIds);
    CHECK(!target.get(game, peer));
    CHECK(!actorRef.get(game, peer));
    auto* local = localRef.get(game, peer);
    CHECK(local && local == peer.object(game, 0));
    MUST(game.destroyObject(local->id()));
    auto* replacement = MUST(game.createObject("Replacement"));
    CHECK(!localRef.get(game, peer));
    MUST(game.destroyObject(replacement->id()));
    host.networkOverride(NetworkSession{});
    MUST(host.load(game, "Host"));
    CHECK(!host.network().active());
    auto* restored = actorRef.get(game, host);
    CHECK(restored && ally.get(game, host));
    MUST(restored->removeComponent<Health>());
    CHECK(!ally.get(game, host) && ally.owner().get(game, host) == restored);
    auto* health = MUST(restored->addComponent<Health>());
    CHECK(ally.get(game, host) == health);
    dynamicSession(game, false);
    if (Net::SceneCredentials::available()) dynamicSession(game, true);
    hierarchy(game);
#if ALPHA_SCENE_UI
    panels(game);
#endif
}
