#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SceneWorld.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <array>
#include <cstring>
#include <vector>
using namespace Alpha::Engine;

namespace {
constexpr WorldRegion regions[]{{"a", {}, 6, 8}, {"b", {10,0,0}, 6, 8}};
constexpr unsigned ids[]{10, 20, 30, 40, 50, 60};
constexpr unsigned offsets[]{0, 3, 4};
constexpr WorldDefinition catalog[]{{"City", regions, {ids, 4}, offsets, {}, 50, 512, true}};

struct Reader {
    Status index(Runtime&, auto entries, auto* files) {
        for (unsigned i = 0; i < entries.size(); ++i)
            files[i].bytes = WorldChunk::headerBytes + 4 * (offsets[i + 1] - offsets[i]);
        return {};
    }
    Status begin(Runtime&, const char* path, const auto& file, unsigned char* dst) {
        const unsigned i = path[0] - 'a';
        const unsigned words[]{WorldChunk::magic,i,0,1,0x3f800000,0,offsets[i+1]-offsets[i],0,i};
        std::memcpy(dst, words, sizeof(words));
        std::memcpy(dst + sizeof(words), ids + offsets[i], file.bytes - sizeof(words));
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*) { return true; }
    void finish() {}
};

using Id = decltype(std::declval<GameObject&>().id());
struct JournalLevels {
    struct Level { const char* name; const unsigned* sourceIds; unsigned count; };
    bool away{};
    unsigned version{}, color = 0x777777;
    std::vector<Id> handles = std::vector<Id>(6);
    bool refuse{}, prepared{};
    unsigned destination{};
    const unsigned* order{ids};
    auto worldLevels() const { return std::array<Level, 2>{{{"City", order, 6}, {"Room", ids, 6}}}; }
    Level currentLevel() const { return worldLevels()[away]; }
    Status stageWorldLevel(Runtime&, unsigned index, std::span<const Id> saved) {
        CHECK(!prepared && index < 2 && index != unsigned(away));
        destination = index;
        prepared = true;
        if (refuse || !reserveWorldHandles(unsigned(saved.size()))) return fail("Rejected load");
        return {};
    }
    void finishWorldLevel(Runtime&, bool commit) {
        CHECK(prepared);
        if (commit) { away = destination; ++version; }
        prepared = false;
    }
    unsigned revision() const { return version; }
    unsigned objectCount() const { return unsigned(handles.size()); }
    int camera(Runtime&) const { return -1; }
    GameObject* object(Runtime& r, unsigned i) { return r.findObject(handles.at(i)); }
    Status releaseWorld(Runtime& r, unsigned i) {
        if (object(r, i)) MUST(r.destroyObject(handles[i]));
        handles[i] = 0;
        return {};
    }
    Status spawnWorld(Runtime& r, unsigned i, bool defaults) {
        CHECK(!handles.at(i));
        auto* obj = MUST(r.createPersistentObject("placed"));
        handles[i] = obj->id();
        if (defaults && i < 4) {
            obj->transform().position.x = i == 3 ? 10.f : 0.f;
            MUST(obj->addComponent(MeshTint{color}));
        }
        return {};
    }
    void restoredWorld(Runtime&, unsigned) {}
    Result<GameObject*> spawn(Runtime& r, const char* name) {
        auto* obj = MUST(r.createObject(name));
        for (unsigned i = 6; i < handles.size(); ++i)
            if (!handles[i]) { handles[i] = obj->id(); return obj; }
        handles.push_back(obj->id());
        return obj;
    }
    bool reserveWorldHandles(unsigned count) { handles.reserve(count); return true; }
    void bindWorldHandles(Runtime&, std::span<const Id> bound) { handles.assign(bound.begin(), bound.end()); }
};
struct Game {
    Runtime& r;
    JournalLevels scenes{};
    SceneWorld<Runtime, JournalLevels, 4, Reader, false> world;
    explicit Game(Runtime& runtime) : r(runtime) {
        MUST(scenes.spawnWorld(r, 4, true));
        MUST(scenes.spawnWorld(r, 5, true));
        tick();
    }
    GameObject* get(unsigned i) { return scenes.object(r, i); }
    Status step() { return world.update(r, scenes, catalog); }
    void tick() {
        for (int i = 0; i < 12; ++i) {
            MUST(step());
            if (!world.usage().pending) return;
        }
        CHECK(false);
    }
    void move(float x) { get(4)->transform().position.x = x; tick(); }
    void change() {
        MUST(world.prepareTransition(r, scenes, catalog));
        world.finishTransition(true);
        for (unsigned i = 0; i < scenes.objectCount(); ++i) MUST(scenes.releaseWorld(r, i));
        scenes.away = !scenes.away;
        ++scenes.version;
        MUST(scenes.spawnWorld(r, 4, true));
        MUST(scenes.spawnWorld(r, 5, true));
        tick();
    }
};

void migration(Game& g) {
    g.move(5);
    CHECK(g.world.usage().resident == 2);
    auto* npc = g.get(0);
    auto* car = MUST(g.scenes.spawn(g.r, "car"));
    MUST(car->addComponent(MeshTint{123}));
    CHECK_ERROR(g.world.track(10, *car));
    CHECK_ERROR(g.world.track(77, *npc));
    CHECK_ERROR(g.world.follow(50));
    MUST(g.world.follow(10));
    MUST(g.world.track(77, *car));
    CHECK_ERROR(g.world.track(78, *car));
    CHECK_ERROR(g.world.follow(10));
    npc->transform().position.x = car->transform().position.x = 10;
    npc->getComponent<MeshTint>()->rgb = 100;
    g.tick();
    CHECK(g.world.regionUsage(0).objects == 2 && g.world.regionUsage(1).objects == 3);
    g.move(10);
    CHECK(g.get(0) == npc && g.world.find(77) == car);
    const auto npcId = npc->id(), carId = car->id();
    g.move(0);
    CHECK(!g.get(0) && !g.world.find(10) && !g.world.find(77));
    CHECK(g.world.tracked(10) && g.world.tracked(77) && !g.world.tracked(78));
    CHECK(!g.r.findObject(npcId) && !g.r.findObject(carId));
    g.move(10);
    CHECK(g.get(0) == g.world.find(10) && g.get(0)->getComponent<MeshTint>()->rgb == 100);
    CHECK(g.world.find(77)->getComponent<MeshTint>()->rgb == 123);
}

std::string save(Game& g) {
    g.move(0);
    g.get(1)->getComponent<MeshTint>()->rgb = 23;
    MUST(g.get(1)->removeComponent<MeshTint>());
    g.get(1)->transform().position.y = 75;
    MUST(g.scenes.releaseWorld(g.r, 2));
    g.move(10);
    CHECK(g.world.objectUsage().saved);
    g.get(3)->setActive(false);
    g.get(3)->getComponent<MeshTint>()->rgb = 901;
    MUST(g.world.prepareTransition(g.r, g.scenes, catalog));
    CHECK_ERROR(g.r.serializeGame());
    g.world.finishTransition(false);
    CHECK(g.get(3) && !g.world.historyBytes());
    auto snapshot = MUST(g.r.serializeGame());
    auto bad = snapshot;
    bad.back() ^= 1;
    CHECK_ERROR(g.r.deserializeGame(bad));
    CHECK(g.get(3) && g.world.find(77));
    g.change();
    CHECK(g.world.historyBytes());
    auto usage = g.world.stateUsage();
    CHECK(usage.history && usage.history + usage.active + usage.available() == usage.budget);
    g.scenes.refuse = true;
    CHECK_ERROR(g.r.deserializeGame(snapshot));
    CHECK(g.scenes.away && !g.scenes.prepared && g.get(4) && g.world.historyBytes() == usage.history);
    g.scenes.refuse = false;
    auto away = MUST(g.r.serializeGame());
    MUST(g.r.deserializeGame(snapshot));
    CHECK(!g.scenes.away && !g.scenes.prepared);
    g.move(0);
    CHECK(!g.world.historyBytes() && !g.get(2) && g.get(1)->transform().position.y == 75);
    g.get(1)->transform().position.y = -9;
    MUST(g.r.deserializeGame(away));
    CHECK(g.scenes.away);
    g.tick();
    g.change();
    CHECK(g.get(1)->transform().position.y == 75);
    return snapshot;
}

void load(Game& g, const std::string& snapshot) {
    for (unsigned i = 0; i < 3; ++i) {
        MUST(g.r.deserializeGame(snapshot));
        g.tick();
        CHECK(g.get(4)->transform().position.x == 10 && g.get(3) && !g.get(3)->active());
        CHECK(g.get(3)->getComponent<MeshTint>()->rgb == 901);
        CHECK(g.world.find(10) == g.get(0) && g.get(0)->getComponent<MeshTint>()->rgb == 100);
        CHECK(g.world.find(77) && g.world.find(77)->getComponent<MeshTint>()->rgb == 123);
        unsigned cars{};
        g.r.each<MeshTint>([&](const MeshTint& tint) { cars += tint.rgb == 123; });
        CHECK(cars == 1);
        g.move(0);
        CHECK(!g.get(0) && !g.get(2) && !g.get(1)->getComponent<MeshTint>());
        CHECK(g.get(1)->transform().position.y == 75);
        g.move(10);
    }
    MUST(g.r.destroyObject(g.world.find(77)->id()));
    MUST(g.r.destroyObject(g.world.find(10)->id()));
    g.tick();
    g.move(0);
    g.move(10);
    CHECK(!g.world.find(10) && !g.get(0) && !g.world.find(77));
    CHECK(g.world.tracked(10) && !g.world.tracked(77));
    g.scenes.color = 9;
    g.get(4)->transform().position.x = 0;
    MUST(g.step());
    CHECK_ERROR(g.step());
    CHECK(!g.get(1) && !g.world.regionUsage(0).resident);
    g.scenes.color = 0x777777;
    g.tick();
    CHECK(g.get(1) && !g.get(2));
}
}

int main(int, char** argv) {
    {
        // The original extension starts with an ordered level hash and the
        // untagged number of slots. Reordering was not safe in this version.
        JournalLevels levels;
        unsigned hash = fixed_detail::mix(fixed_detail::hash("City"), detail::worldKey(catalog[0]));
        for (auto id : ids) hash = fixed_detail::mix(hash, id);
        unsigned char bytes[64]{};
        FixedWriter out(bytes, sizeof bytes, 1);
        MUST(out.write(hash, 6u));
        FixedReader in(bytes, MUST(out.finish()), 1);
        detail::WorldSaveLayout original;
        MUST(original.read(in));
        MUST(in.finish());
        CHECK(!original.tagged && original.matches(levels.currentLevel(), catalog));
        constexpr unsigned changed[]{10, 20, 30, 40, 60, 50};
        levels.order = changed;
        CHECK(!original.matches(levels.currentLevel(), catalog));
    }
    {
        detail::WorldHistory history;
        auto encode = [](FixedWriter& out) { return out.write(42u); };
        MUST(history.store(1, 1024, encode));
        auto one = history.bytes();
        CHECK_ERROR(history.store(2, 1024, encode, 2 * one - 1));
        CHECK(history.bytes() == one && !history.get(1).empty() && history.get(2).empty());
        MUST(history.store(2, 1024, encode, 2 * one));
        unsigned char bytes[256];
        FixedWriter out(bytes, sizeof bytes, 1);
        MUST(history.write(out));
        FixedReader in(bytes, MUST(out.finish()), 1);
        detail::WorldHistory pending;
        CHECK_ERROR(pending.read(in, [](unsigned) { return 1024u; }, 2 * one - 1));
        CHECK(pending.bytes() == one && history.bytes() == 2 * one);
    }
    const Config config{.workers = 1, .headless = true};
    std::string snapshot;
    {
        auto runtime = MUST(Runtime::create(config, argv[0]));
        Game game(runtime);
        migration(game);
        snapshot = save(game);
    }
    auto fresh = MUST(Runtime::create(config, argv[0]));
    Game game(fresh);
    // Reorder the two always-resident scene objects between game builds.
    constexpr unsigned reordered[]{10, 20, 30, 40, 60, 50};
    game.scenes.order = reordered;
    ++game.scenes.version;
    MUST(fresh.deserializeGame(snapshot));
    game.tick();
    CHECK(game.get(5)->transform().position.x == 10 && game.get(4)->transform().position.x == 0);
    game.scenes.order = ids;
    ++game.scenes.version;
    load(game, snapshot);
    JournalLevels other;
    CHECK_ERROR(game.world.update(fresh, other, catalog));
    auto moved = std::move(fresh);
    CHECK(game.world.accepts(moved, game.scenes));
    CHECK_ERROR(game.world.update(fresh, game.scenes, catalog));
    auto again = MUST(moved.serializeGame());
    MUST(moved.deserializeGame(again));
    MUST(game.world.update(moved, game.scenes, catalog));
}
