#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SceneReplication.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <array>
#include <chrono>
#include <limits>

using namespace Alpha::Engine;
namespace {
struct Stats {
    struct Vitals { int hp{}; float regen{}; } vitals;
    bool active{};
    float local{};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=transient]] unsigned cache{};
#else
    static constexpr void networkFields(auto visit) {
        visit.template operator()<&Stats::vitals, &Vitals::hp>("vitals.hp");
        visit.template operator()<&Stats::vitals, &Vitals::regen>("vitals.regen");
        visit.template operator()<&Stats::active>("active");
        visit.template operator()<&Stats::local>("local");
    }
#endif
};
struct Restricted {
    int value{};
    unsigned secret{};
    static constexpr void networkFields(auto visit) { visit.template operator()<&Restricted::value>("value"); }
};
constexpr auto game = [](auto& fields) {
    fields.template component<Stats>("Stats");
    fields.template component<Restricted>("Restricted");
};

void configuration() {
    Net::scene_fields::Binding fields{1, {}};
    fields.transform({true, true, true});
    CHECK(fields.symbols.size() == 3);
    Net::scene_fields::Schema packed, separate;
    packed.fields(fields.symbols);
    separate.number(9);
    for (auto path : {"Transform.position", "Transform.rotation", "Transform.scale"})
        for (auto axis : {".x", ".y", ".z"})
            separate.field(std::string(path) + axis, Net::scene_fields::Scalar::of<float>());
    CHECK(packed.value == separate.value);
    for (const auto& field : fields.symbols)
        CHECK(field.component == fields.symbols.front().component);
    fields.field<Stats, &Stats::active>("Stats", "active");
    CHECK(fields.symbols.back().component != fields.symbols.front().component);
    static_assert(NetworkSession{}.valid() && NetworkSession{}.ipv4() == 0x7f000001u);
    static_assert(NetworkSession{.role=1, .port=0, .address="0.0.0.0"}.valid());
    static_assert(!NetworkSession{.role=2, .address="0.0.0.0"}.valid());
    static_assert(!NetworkSession{.role=2, .port=0}.valid() && !NetworkSession{.role=3}.valid());
    static_assert(!NetworkSession{.tickRate=121}.valid() && !NetworkSession{.tickRate=0}.valid());
    static_assert(!NetworkSession{.address="1.2.3.256"}.valid() && !NetworkSession{.address="1.2.3"}.valid());
    static_assert(!NetworkSession{.address="224.1.1.1"}.valid() && !NetworkSession{.port=65536}.valid());
    for (auto invalid : {"hp", ".hp", "A.1", "A.", "A.b,A.b", "A.b,A.c,A.b", "A.b,,A.c", "A.b,",
                         "A..b", "A.b, A.c", "A.b[0]", "A.b,A.b.c,A.b"})
        CHECK(!(NetworkIdentity{1, invalid}.valid()));
    CHECK((NetworkIdentity{1, "A.b.x,A.b,B.c,A.b1"}.valid()));
    CHECK(!(NetworkIdentity{1, std::string("A.x\0B.x", 7)}.valid()));
    CHECK(!(NetworkIdentity{1, "A." + std::string(4095, 'x')}.valid()));

    std::string names;
    Net::visitNetworkFields<Stats>([&]<auto...>(std::string_view name) { names.append(name).append(","); });
    CHECK(names == "vitals.hp,vitals.regen,active,local,");
#if ALPHA_HAS_STATIC_REFLECTION
    struct Unsafe {
        int* ptr;
        int& ref;
        int bit : 4;
        const int fixed{};
        volatile int shared{};
        std::string text;
        [[=transient]] int cache;
    private:
        int hidden{};
    };
    Net::visitNetworkFields<Unsafe>([]<auto...>(auto) { CHECK(false); });
#endif
}

void snapshot(Runtime& runtime) {
    auto& a = *MUST(runtime.createObject("A"));
    auto& b = *MUST(runtime.createObject("B"));
    MUST(a.addComponent(NetworkTransform{true, false, false}));
    Net::SceneReplication send, receive;
    CHECK_ERROR(send.add(a, 7, game));
    MUST(a.addComponent(NetworkIdentity{0, "Stats.vitals.hp,Stats.active"}));
    CHECK_ERROR(send.add(a, 7, game));
    MUST(a.addComponent(Stats{{-2, 3.f}, true, 4.f}));
    CHECK_ERROR(send.add(a, 0, game));
    MUST(b.addComponent(NetworkIdentity{1, "Stats.vitals.regen"}));
    MUST(b.addComponent(Stats{{42, .75f}, false, 3.f}));
    MUST(b.addComponent(NetworkAnimator{true, false, false, false, false}));
    CHECK_ERROR(send.add(b, 1, game));
    MUST(b.addComponent(Animator{.group=1, .clip=2}));
    a.transform().position = {4, 5, 6};
    MUST(send.add(a, 7, game));
    MUST(send.add(b, 2, game));
    MUST(send.finalize());
    CHECK_ERROR(send.add(a, 7));
    CHECK_ERROR(send.finalize());
    CHECK(send.bytes() == 25);
    std::array<unsigned char, 25> bytes{};
    MUST(send.capture(runtime, bytes));
    CHECK(bytes[0] == 2 && bytes[1] == 0 && bytes[8] == 1 && bytes[9] == 254 && bytes[12] == 255);
    CHECK_ERROR(send.capture(runtime, std::span(bytes).first(24)));

    auto& replicaB = *MUST(runtime.createObject("Replica B"));
    MUST(replicaB.addComponent(*b.getComponent<NetworkIdentity>()));
    MUST(replicaB.addComponent(*b.getComponent<NetworkAnimator>()));
    MUST(replicaB.addComponent(Animator{.group=3, .speed=8}));
    MUST(replicaB.addComponent(Stats{}));
    auto& replicaA = *MUST(runtime.createObject("Replica A"));
    MUST(replicaA.addComponent(NetworkIdentity{7, "Stats.active,Stats.vitals.hp"}));
    MUST(replicaA.addComponent(*a.getComponent<NetworkTransform>()));
    MUST(replicaA.addComponent(Stats{{0, 9.f}, false, 11.f}));
    replicaA.transform().rotation.x = 99;
    MUST(receive.add(replicaB, 123, game));
    MUST(receive.add(replicaA, 124, game));
    MUST(receive.finalize());
    CHECK(send.schema() == receive.schema());
    Net::SceneReplication different, duplicate;
    MUST(different.add(b, 2, game));
    MUST(different.add(a, 8, game));
    MUST(different.finalize());
    CHECK(different.bytes() == send.bytes() && different.schema() != send.schema());
    MUST(duplicate.add(a, 7, game));
    MUST(duplicate.add(replicaA, 8, game));
    CHECK_ERROR(duplicate.finalize());

    auto corrupt = bytes;
    corrupt[8] = 3;
    CHECK(!MUST(receive.receive(runtime, corrupt)));
    CHECK_ERROR(receive.apply(runtime, corrupt));
    for (unsigned exponent : {16u, 20u, 24u}) {
        corrupt = bytes;
        corrupt[exponent] = 0x7f;
        corrupt[exponent - 1] = 0x80;
        CHECK_ERROR(receive.apply(runtime, corrupt));
    }
    CHECK_ERROR(receive.apply(runtime, std::span(bytes).first(24)));
    CHECK(replicaB.getComponent<Animator>()->clip == 0 && replicaA.getComponent<Stats>()->vitals.hp == 0);
    MUST(receive.apply(runtime, bytes));
    CHECK(replicaB.getComponent<Animator>()->clip == 2 && replicaB.getComponent<Animator>()->group == 3);
    CHECK(replicaB.getComponent<Animator>()->speed == 8 && replicaB.getComponent<Stats>()->vitals.regen == .75f);
    const auto& stats = *replicaA.getComponent<Stats>();
    CHECK(stats.vitals.hp == -2 && stats.active && stats.local == 11.f && stats.vitals.regen == 9.f);
    CHECK(replicaA.transform().position.z == 6 && replicaA.transform().rotation.x == 99);
    replicaB.getComponent<Animator>()->clip = 9;
    MUST(replicaA.removeComponent<Stats>());
    CHECK_ERROR(receive.receive(runtime, bytes));
    CHECK_ERROR(receive.apply(runtime, bytes));
    CHECK(replicaB.getComponent<Animator>()->clip == 9);
    MUST(replicaA.addComponent(Stats{}));
    MUST(receive.apply(runtime, bytes));
    CHECK(replicaA.getComponent<Stats>()->vitals.hp == -2);
    MUST(runtime.destroyObject(replicaA.id()));
    CHECK_ERROR(receive.apply(runtime, bytes));
    b.getComponent<Stats>()->vitals.regen = std::numeric_limits<float>::infinity();
    CHECK_ERROR(send.capture(runtime, bytes));

    MUST(a.addComponent(Restricted{}));
    for (auto path : {"Stats.cache", "Stats.vitals", "Stats.nope", "Restricted.secret", "Transform.scale.x",
                      "NetworkSession.port", "Missing.hp"}) {
        a.getComponent<NetworkIdentity>()->fields = path;
        Net::SceneReplication denied;
        CHECK_ERROR(denied.add(a, 7, game));
    }
}

void replicas(Runtime& runtime) {
    using Net::SceneReplication;
    auto prototype = [&](unsigned id, unsigned capacity, int initial) {
        auto* object = MUST(runtime.createObject("Template"));
        MUST(object->addComponent(NetworkIdentity{id, "Stats.vitals.hp,Stats.active"}));
        MUST(object->addComponent(NetworkTransform{true, false, false}));
        MUST(object->addComponent(NetworkPrefab{capacity}));
        MUST(object->addComponent(Stats{{initial}, true, float(initial)}));
        MUST(object->addComponent(Restricted{initial, 99}));
        MUST(object->addComponent(Rectangle{.width=42}));
        object->transform().rotation.x = float(initial);
        return object;
    };
    auto binding = [](auto& fields) {
        game(fields);
        fields.template local<Restricted>(); // Also named by game. Must not clone twice.
        fields.template local<Rectangle>();
        fields.template local<NetworkPrefab>();
    };
    auto* invalid = MUST(runtime.createObject("Bad template"));
    MUST(invalid->addComponent(NetworkPrefab{}));
    SceneReplication bad;
    CHECK_ERROR(bad.add(*invalid, 1, binding));
    MUST(invalid->addComponent(NetworkIdentity{}));
    MUST(invalid->addComponent(NetworkPrediction{}));
    CHECK_ERROR(bad.add(*invalid, 1, binding));
    MUST(invalid->removeComponent<NetworkPrediction>());
    invalid->getComponent<NetworkPrefab>()->capacity = 0;
    CHECK_ERROR(bad.add(*invalid, 1, binding));
    CHECK(invalid->active());

    SceneReplication host, client, different;
    auto* a = prototype(4, 2, 6);
    auto* b = prototype(5, 1, 7);
    auto* aLocal = prototype(4, 2, 24);
    auto* bLocal = prototype(5, 1, 25);
    auto* local = MUST(runtime.createObject("Local"));
    auto* remote = MUST(runtime.createObject("Remote"));
    for (auto* fixed : {local, remote}) {
        MUST(fixed->addComponent(NetworkIdentity{8, "Stats.active"}));
        MUST(fixed->addComponent(Stats{}));
    }
    auto bind = [&](SceneReplication& plan, GameObject* first, GameObject* second, GameObject* fixed) {
        MUST(plan.add(*first, 0, binding));
        MUST(plan.add(*second, 0, binding));
        MUST(plan.add(*fixed, 0, binding));
        MUST(plan.finalize());
    };
    bind(host, a, b, local);
    bind(client, bLocal, aLocal, remote);
    CHECK(!a->active() && !bLocal->active() && local->active());
    std::array<unsigned char, 64> packet{};
    CHECK(host.schema() == client.schema() && host.bytes() == packet.size());
    bind(different, prototype(4, 1, 7), prototype(5, 2, 9), local);
    CHECK(host.bytes() == different.bytes() && host.schema() != different.schema());
    SceneReplication huge;
    for (unsigned i = 0; i < 7; ++i) MUST(huge.add(*prototype(100 + i, 256, 0), 0, binding));
    CHECK_ERROR(huge.finalize());

    MUST(host.capture(runtime, packet));
    CHECK(std::ranges::all_of(packet, [](auto byte) { return byte == 0; }));
    packet.back() = 1;
    CHECK(!MUST(client.receive(runtime, packet)));
    CHECK_ERROR(host.spawn(runtime, 123));
    auto* first = MUST(host.spawn(runtime, 4));
    auto* second = MUST(host.spawn(runtime, 4));
    auto* third = MUST(host.spawn(runtime, 5));
    CHECK_ERROR(host.spawn(runtime, 4));
    auto id = [](GameObject* object) { return object->getComponent<NetworkIdentity>()->networkId; };
    const unsigned one = id(first), two = id(second), three = id(third);
    CHECK(one != 4 && one != 8 && two != 5 && one != two && one != three && two != three);
    CHECK(first->active() && !first->getComponent<NetworkPrefab>());
    CHECK(host.find(runtime, one) == first && !client.find(runtime, one));
    CHECK(first->getComponent<Rectangle>()->width == 42 && first->getComponent<Restricted>()->value == 6);
    CHECK(first->getComponent<Net::NetworkReplica>()->prefabId == 4);
    local->getComponent<Stats>()->active = true;
    first->getComponent<Stats>()->vitals.hp = 92;
    first->transform().position.x = 51;
    MUST(host.capture(runtime, packet));
    auto poison = packet;
    poison.back() = 0x7f;
    poison[poison.size() - 2] = 0x80;
    CHECK(!MUST(client.receive(runtime, poison)));
    CHECK(!client.find(runtime, one) && !remote->getComponent<Stats>()->active);
    poison = packet;
    std::copy_n(poison.begin() + 1, 4, poison.begin() + 22); // Duplicate ID in another slot.
    CHECK(!MUST(client.receive(runtime, poison)));
    poison = packet;
    poison[1] = 8; // Authored ID with the same low slot bits.
    CHECK(!MUST(client.receive(runtime, poison)));
    CHECK(!client.find(runtime, one));

    // Roll back staged clones when a later local template loses a component.
    MUST(bLocal->removeComponent<Restricted>());
    CHECK_ERROR(client.receive(runtime, packet));
    unsigned alive{};
    runtime.each<Net::NetworkReplica>([&](const Net::NetworkReplica&) { ++alive; });
    CHECK(alive == 3 && !client.find(runtime, one) && !remote->getComponent<Stats>()->active);
    MUST(bLocal->addComponent(Restricted{25, 99}));
    MUST(client.apply(runtime, packet));
    auto* clone = client.find(runtime, one);
    CHECK(clone && clone->transform().position.x == 51 && clone->transform().rotation.x == 24);
    CHECK(clone->getComponent<Stats>()->vitals.hp == 92 && clone->getComponent<Stats>()->local == 24);
    CHECK(clone->getComponent<Restricted>()->value == 24 && remote->getComponent<Stats>()->active);
    auto original = clone->id();
    MUST(client.apply(runtime, packet));
    CHECK(client.find(runtime, one)->id() == original);
    MUST(runtime.destroyObject(original));
    MUST(client.apply(runtime, packet));
    original = client.find(runtime, one)->id();

    // The client misses the despawn frame. A new generation must still
    // replace the old object, including any unreplicated client state.
    MUST(host.despawn(runtime, one));
    auto* replacement = MUST(host.spawn(runtime, 4));
    const unsigned next = id(replacement);
    CHECK(next != one);
    CHECK_ERROR(host.despawn(runtime, one));
    MUST(runtime.destroyObject(second->id()));
    MUST(host.capture(runtime, packet));
    MUST(client.apply(runtime, packet));
    CHECK(!client.find(runtime, one) && !runtime.findObject(original));
    CHECK(client.find(runtime, next) && !client.find(runtime, two) && client.find(runtime, three));

    SceneReplication restored;
    bind(restored, aLocal, bLocal, remote);
    MUST(restored.bindReplica(*client.find(runtime, next)));
    CHECK_ERROR(restored.bindReplica(*client.find(runtime, next)));
    CHECK_ERROR(restored.bindReplica(*a));
    auto* saved = client.find(runtime, three);
    auto* marker = saved->getComponent<Net::NetworkReplica>();
    marker->prefabId = 4;
    CHECK_ERROR(restored.bindReplica(*saved));
    marker->prefabId = 5;
    MUST(restored.bindReplica(*saved));
    decltype(packet) copy{};
    MUST(restored.capture(runtime, copy));
    CHECK(copy == packet);
    MUST(restored.clearReplicas(runtime));
    MUST(host.clearReplicas(runtime));
    CHECK(!host.find(runtime, next) && !client.find(runtime, next));
    Runtime::CreationScope::Storage journal;
    unsigned scoped{};
    {
        auto owner = runtime.ownObjects(journal, 0);
        scoped = id(MUST(host.spawn(runtime, 4)));
        MUST(host.capture(runtime, packet));
        MUST(client.apply(runtime, packet));
    }
    CHECK(host.find(runtime, scoped) && client.find(runtime, scoped));
    MUST(journal.clear(runtime));
    CHECK(!host.find(runtime, scoped) && !client.find(runtime, scoped));
    runtime.each<Net::NetworkReplica>([](const Net::NetworkReplica&) { CHECK(false); });
}

struct Hooks {
    unsigned failAt{};
    std::vector<unsigned> createdIds, restoredIds, removedIds;

    static unsigned id(GameObject* actor) {
        return actor ? actor->getComponent<NetworkIdentity>()->networkId : 0;
    }
    static unsigned check(GameObject& actor, GameObject* parent) {
        const auto& marker = *actor.getComponent<Net::NetworkReplica>();
        CHECK(marker.parentId == id(parent));
        CHECK(marker.rootId == (parent ? parent->getComponent<Net::NetworkReplica>()->rootId : id(&actor)));
        CHECK(actor.active() && !actor.getComponent<NetworkPrefab>());
        return marker.sourceId;
    }
    Status created(GameObject& actor, GameObject* parent) {
        const auto source = check(actor, parent);
        createdIds.push_back(source);
        if (source == failAt) return fail("Reject scene attachment");
        return {};
    }
    Status restored(GameObject& actor, GameObject* parent) {
        restoredIds.push_back(check(actor, parent));
        if (restoredIds.back() == failAt) return fail("Reject restored attachment");
        return {};
    }
    void removing(GameObject& actor) {
        removedIds.push_back(actor.getComponent<Net::NetworkReplica>()->sourceId);
    }
};

void trees(Runtime& runtime) {
    using Net::SceneReplication;
    auto make = [&](SceneReplication& plan, bool reorder, bool reparent = false) {
        auto* root = MUST(runtime.createObject("Vehicle"));
        auto* child = MUST(runtime.createObject("Turret"));
        auto* grandchild = MUST(runtime.createObject("Muzzle"));
        auto* local = MUST(runtime.createObject("Decoration"));
        MUST(root->addComponent(NetworkIdentity{70, {}}));
        MUST(root->addComponent(NetworkTransform{true, false, false}));
        MUST(root->addComponent(NetworkPrediction{}));
        MUST(root->addComponent(NetworkPrefab{2}));
        MUST(child->addComponent(NetworkIdentity{10, "Stats.vitals.hp"}));
        MUST(child->addComponent(Stats{{25}, true, 1.f}));
        MUST(grandchild->addComponent(NetworkIdentity{20, {}}));
        MUST(grandchild->addComponent(NetworkTransform{true, false, false}));
        MUST(grandchild->addComponent(NetworkPrediction{}));
        MUST(local->addComponent(Restricted{reorder ? 4 : 5, 77}));
        if (!reorder) MUST(plan.add(*root, 1, game));
        MUST(plan.add(*grandchild, 3, game, reparent ? 70 : 10));
        MUST(plan.add(*local, 30, game, 70));
        MUST(plan.add(*child, 2, game, 70));
        if (reorder) MUST(plan.add(*root, 1, game));
        MUST(plan.finalize());
        CHECK(!root->active() && !child->active() && !grandchild->active() && !local->active());
    };
    SceneReplication host, peer, wrong;
    make(host, false);
    make(peer, true);
    make(wrong, true, true);
    CHECK(host.schema() == peer.schema() && peer.schema() != wrong.schema());
    std::array<unsigned char, 88> packet{};
    CHECK(host.bytes() == packet.size());
    CHECK_ERROR(host.spawn(runtime, 10));
    const std::vector<unsigned> forward{1, 2, 30, 3}, reverse{3, 30, 2, 1};
    Hooks hooks;
    hooks.failAt = 3;
    CHECK_ERROR(host.spawn(runtime, 70, hooks));
    CHECK(hooks.createdIds == forward && hooks.removedIds == reverse && !host.replicaVersion());
    runtime.each<Net::NetworkReplica>([](const Net::NetworkReplica&) { CHECK(false); });
    hooks = {};
    auto* model = MUST(host.spawn(runtime, 70, hooks));
    CHECK(hooks.createdIds == forward);
    const auto a = Hooks::id(model), b = Hooks::id(MUST(host.spawn(runtime, 70)));
    CHECK_ERROR(host.spawn(runtime, 70));
    auto* arm = host.find(runtime, a, 10);
    auto* tip = host.find(runtime, a, 20);
    CHECK(arm && tip && arm != host.find(runtime, b, 10));
    CHECK(tip->getComponent<NetworkPrediction>() && model->getComponent<NetworkPrediction>());
    CHECK(host.find(runtime, Hooks::id(tip), 70) == model && !host.find(runtime, a, 2));
    unsigned nodes{};
    host.eachReplica([&](unsigned prefabId, unsigned id, auto object) {
        GameObject* item = runtime.findObject(object);
        CHECK(item->getComponent<Net::NetworkReplica>()->prefabId == prefabId);
        CHECK(item == host.find(runtime, id) && Hooks::id(item) == id);
        CHECK(id != 10 && id != 20 && id != 30 && id != 70);
        ++nodes;
    });
    CHECK(nodes == 8);
    arm->getComponent<Stats>()->vitals.hp = 81;
    tip->transform().position.y = 8;
    MUST(host.capture(runtime, packet));
    auto malformed = packet;
    // Delete only the last child or change just its generation.
    std::fill(malformed.end() - 16, malformed.end(), 0);
    CHECK(!MUST(peer.receive(runtime, malformed)));
    malformed = packet;
    malformed[malformed.size() - 16] ^= 128;
    CHECK(!MUST(peer.receive(runtime, malformed)));
    CHECK(!peer.replicaVersion());
    MUST(peer.apply(runtime, packet, hooks));
    auto revision = peer.replicaVersion();
    MUST(peer.apply(runtime, packet, hooks));
    CHECK(revision && revision == peer.replicaVersion());
    CHECK(peer.find(runtime, a, 20)->transform().position.y == 8);
    CHECK(peer.find(runtime, a, 10)->getComponent<Stats>()->vitals.hp == 81);
    CHECK(peer.find(runtime, b, 10)->getComponent<Stats>()->vitals.hp == 25);
    CHECK(peer.find(runtime, a, 30)->getComponent<Restricted>()->value == 4);

    // Replace a whole generation while the peer misses the removal frame.
    // Failing to attach one grandchild must preserve both old trees.
    hooks = {};
    MUST(host.despawn(runtime, Hooks::id(tip), hooks));
    CHECK(!host.find(runtime, a) && host.find(runtime, b) && hooks.removedIds == reverse);
    auto replacement = Hooks::id(MUST(host.spawn(runtime, 70)));
    CHECK(replacement != a && replacement != b);
    MUST(host.capture(runtime, packet));
    hooks = {};
    hooks.failAt = 3;
    CHECK_ERROR(peer.apply(runtime, packet, hooks));
    CHECK(peer.replicaVersion() == revision && hooks.removedIds == reverse);
    CHECK(peer.find(runtime, a, 20) && peer.find(runtime, b) && !peer.find(runtime, replacement));
    hooks = {};
    MUST(peer.apply(runtime, packet, hooks));
    CHECK(!peer.find(runtime, a) && peer.find(runtime, replacement) && hooks.removedIds == reverse);
    CHECK(peer.replicaVersion() != revision);
    MUST(host.despawn(runtime, b));
    MUST(host.capture(runtime, packet));
    MUST(peer.apply(runtime, packet));

    // Restore in reverse order. Do not invoke any hooks on incomplete saves.
    SceneReplication saved;
    make(saved, true);
    auto* leaf = peer.find(runtime, replacement, 20);
    auto& marker = *leaf->getComponent<Net::NetworkReplica>();
    auto parent = marker.parentId;
    marker.parentId = replacement;
    CHECK_ERROR(saved.bindReplica(*leaf));
    marker.parentId = parent;
    MUST(saved.bindReplica(*leaf));
    hooks = {};
    CHECK_ERROR(saved.finishRestore(runtime, hooks));
    CHECK(hooks.restoredIds.empty());
    for (unsigned templateId : {30u, 10u, 70u})
        MUST(saved.bindReplica(*peer.find(runtime, replacement, templateId)));
    hooks.failAt = 3;
    CHECK_ERROR(saved.finishRestore(runtime, hooks));
    CHECK(hooks.restoredIds == forward && hooks.removedIds == reverse);
    CHECK(saved.find(runtime, replacement, 20) == leaf);
    hooks = {};
    MUST(saved.finishRestore(runtime, hooks));
    CHECK(hooks.restoredIds == forward);
    decltype(packet) restored{};
    MUST(saved.capture(runtime, restored));
    CHECK(restored == packet);
    MUST(saved.clearReplicas(runtime, hooks));
    MUST(host.clearReplicas(runtime));
    CHECK(hooks.removedIds == reverse);
    runtime.each<Net::NetworkReplica>([](const Net::NetworkReplica&) { CHECK(false); });

    SceneReplication cycle, missing, nested, large;
    auto* x = MUST(runtime.createObject("First"));
    auto* y = MUST(runtime.createObject("Second"));
    MUST(cycle.add(*x, 1, game, 2));
    MUST(cycle.add(*y, 2, game, 1));
    CHECK_ERROR(cycle.finalize());
    MUST(missing.add(*x, 1, game, 2));
    CHECK_ERROR(missing.finalize());
    MUST(x->addComponent(NetworkIdentity{}));
    MUST(x->addComponent(NetworkPrefab{NetworkSession::maxBytes / 4}));
    CHECK_ERROR(nested.add(*x, 1, game, 2));
    MUST(large.add(*x, 1, game));
    MUST(large.finalize());
    CHECK(large.bytes() == NetworkSession::maxBytes);
    SceneReplication overflow;
    MUST(overflow.add(*x, 1, game));
    MUST(overflow.add(*y, 2, game, 1));
    CHECK_ERROR(overflow.finalize());
}

void bench(Runtime& runtime) {
    constexpr unsigned objects = 128, repetitions = 500;
    Net::SceneReplication plan;
    for (unsigned i = 1; i <= objects; ++i) {
        auto* actor = MUST(runtime.createObject("Unit"));
        MUST(actor->addComponent(NetworkIdentity{i, "Stats.vitals.hp,Stats.active"}));
        MUST(actor->addComponent(Stats{{int(i), .5f}, true, 4.f}));
        MUST(actor->addComponent(NetworkTransform{}));
        MUST(plan.add(*actor, i, game));
    }
    MUST(plan.finalize());
    std::vector<unsigned char> bytes(plan.bytes());
    auto measure = [&](auto operation) {
        using namespace std::chrono;
        std::array<double, 21> times;
        for (auto& elapsed : times) {
            const auto start = steady_clock::now();
            for (unsigned i = 0; i < repetitions; ++i) MUST(operation());
            elapsed = duration<double, std::micro>(steady_clock::now() - start).count() / repetitions;
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    };
    auto capture = measure([&] { return plan.capture(runtime, bytes); });
    auto apply = measure([&] { return plan.apply(runtime, bytes); });
    std::printf("%u objects, %u bytes, capture %.3f us, apply %.3f us (median)\n", objects, plan.bytes(), capture, apply);

    Net::SceneReplication host, peer;
    for (auto* endpoint : {&host, &peer}) {
        auto* actor = MUST(runtime.createObject("Prefab"));
        MUST(actor->addComponent(NetworkIdentity{1, "Stats.vitals.hp,Stats.active"}));
        MUST(actor->addComponent(NetworkPrefab{objects}));
        MUST(actor->addComponent(Stats{}));
        MUST(actor->addComponent(NetworkTransform{}));
        MUST(endpoint->add(*actor, 0, game));
        MUST(endpoint->finalize());
    }
    bytes.resize(host.bytes());
    for (unsigned i = 1; i <= objects; ++i)
        MUST(host.spawn(runtime, 1))->getComponent<Stats>()->vitals.hp = int(i);
    MUST(host.capture(runtime, bytes));
    MUST(peer.apply(runtime, bytes));
    capture = measure([&] { return host.capture(runtime, bytes); });
    apply = measure([&] { return peer.apply(runtime, bytes); });
    std::printf("%u replicas, %u bytes, capture %.3f us, apply %.3f us (median)\n", objects, host.bytes(), capture, apply);
    MUST(host.clearReplicas(runtime));
    MUST(peer.clearReplicas(runtime));
    auto cycle = measure([&] {
        const auto* actor = MUST(host.spawn(runtime, 1));
        MUST(host.capture(runtime, bytes));
        MUST(peer.apply(runtime, bytes));
        MUST(host.despawn(runtime, actor->getComponent<NetworkIdentity>()->networkId));
        MUST(host.capture(runtime, bytes));
        return peer.apply(runtime, bytes);
    });
    std::printf("Spawn and despawn with both snapshots, %.3f us (median)\n", cycle);
}
}

int main(int argc, char** argv) {
    configuration();
    auto runtime = MUST(Runtime::create({.workers=1, .headless=true}, argv[0]));
    snapshot(runtime);
    replicas(runtime);
    trees(runtime);
    if (argc > 1 && std::string_view(argv[1]) == "--bench") bench(runtime);
}
