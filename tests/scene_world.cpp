#include "Check.hpp"
#include <Alpha/Engine/Authoring/WorldBuilder.hpp>
#include <Alpha/Engine/SceneWorld.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <cstring>
#include <optional>
#include <vector>

using namespace Alpha::Engine;

namespace {
void nativeArchive() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* original = MUST(runtime.createObject("arch"));
    auto id = original->id();
    original->transform().position.x = 95;
    original->setActive(false);
    MUST(original->addComponent(MeshTint{0xabc123}));
    unsigned char bytes[4096]{};
    FixedWriter out(bytes, sizeof(bytes), 8);
    MUST(original->captureRegion(out));
    auto size = MUST(out.finish());
    MUST(runtime.destroyObject(id));
    auto* restored = MUST(runtime.createObject("arch"));
    FixedReader in(bytes, size, 8);
    MUST(restored->restoreRegion(in));
    MUST(in.finish());
    CHECK(!runtime.findObject(id) && restored->id() != id);
    CHECK(!restored->active() && restored->transform().position.x == 95);
    CHECK(restored->getComponent<MeshTint>() && restored->getComponent<MeshTint>()->rgb == 0xabc123);
}
constexpr WorldRegion regions[]{{"a", {0, 0, 0}, 4, 6}, {"b", {20, 0, 0}, 4, 6}};
constexpr unsigned managed[]{101, 303};
constexpr unsigned offsets[]{0, 1, 2};
constexpr WorldDefinition world{"Map", regions, managed, offsets, {20, 0, 0}, 202, 256, true};
struct Mock {
    std::string files[2];
    Mock() {
        for (unsigned id = 0; id < 2; ++id) {
            Authoring::WorldRegionData entry{};
            entry.objects = {managed[id]};
            entry.cells = {{0, 0}, {1, 0}};
            files[id] = entry.encode(id, {});
        }
    }
};
struct Reader {
    Status index(Mock& mock, auto entries, auto* records) {
        for (unsigned i = 0; i < entries.size(); ++i)
            records[i].bytes = unsigned(mock.files[i].size());
        return {};
    }
    Status begin(Mock& mock, const char* path, const auto&, unsigned char* dest) {
        auto& file = mock.files[path[0] - 'a'];
        std::memcpy(dest, file.data(), file.size());
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*) { return true; }
    void finish() {}
};
struct Scenes {
    struct Item {
        bool active{true};
        Transform pose{};
        Transform& transform() { return pose; }
        void setActive(bool v) { active = v; }
    } objects[3];
    unsigned order[3]{303, 202, 101};
    struct Level {
        const char* name;
        const unsigned* sourceIds;
        unsigned count;
    };
    const char* name{"Map"};
    unsigned version{};
    unsigned revision() const { return version; }
    int view{1};
    Level currentLevel() { return {name, order, 3}; }
    int camera(Mock&) { return view; }
    Item* object(Mock&, unsigned i) {
        CHECK(i < 3);
        return &objects[i];
    }
};
using Session = SceneWorld<Mock, Scenes, 4, Reader>;

Status tick(auto& s, Mock& mock, auto& scenes, const WorldDefinition& def = world) {
    for (int i = 0; i < 8; ++i) {
        auto status = s.update(mock, scenes, {&def, 1});
        if (!status || !s.usage().pending) return status;
    }
    return fail("World did not settle");
}

struct Live {
    struct Item {
        Transform pose{};
        unsigned handle{}, health{50};
        bool enabled{true}, reject{};
        Transform& transform() { return pose; }
        bool active() const { return enabled; }
        void setActive(bool v) { enabled = v; }
        Status captureRegion(FixedWriter& out) const {
            if (reject) return fail("Cannot capture");
            return out.write(pose, health, enabled);
        }
        Status restoreRegion(FixedReader& in) { return in.read(pose, health, enabled); }
    };
    static constexpr unsigned ids[]{101, 202, 303, 404};
    unsigned serial{}, reloads{};
    std::optional<Item> items[4];
    Live() {
        items[1].emplace();
        items[3].emplace().pose.position.x = 20;
    }
    unsigned revision() const { return 1; }
    Scenes::Level currentLevel() { return {"Map", ids, 4}; }
    int camera(Mock&) { return -1; }
    Item* object(Mock&, unsigned i) { return items[i] ? &*items[i] : nullptr; }
    Status spawnWorld(Mock&, unsigned i, bool) {
        CHECK(!items[i]);
        items[i].emplace().handle = ++serial;
        return {};
    }
    void restoredWorld(Mock&, unsigned) { ++reloads; }
    Status releaseWorld(Mock&, unsigned i) {
        items[i].reset();
        return {};
    }
};

void lifecycle() {
    Mock mock;
    Live scene;
    SceneWorld<Mock, Live, 4, Reader> session;
    MUST(tick(session, mock, scene));
    CHECK(scene.items[0] && !scene.items[2] && session.regionUsage(0).objects == 1);
    auto& first = *scene.items[0];
    const auto handle = first.handle;
    first.health = 12;
    first.enabled = false;
    first.pose.position.z = 33;
    scene.items[1]->pose.position.x = 20;
    first.reject = true;
    CHECK_ERROR(tick(session, mock, scene));
    CHECK(scene.items[0] && first.handle == handle && session.regionUsage(0).resident);
    first.reject = false;
    MUST(tick(session, mock, scene));
    auto old = session.regionUsage(0);
    CHECK(!scene.items[0] && scene.items[2] && !old.resident && !old.chunk && old.state);
    CHECK(session.objectUsage().saved == old.state && session.regionUsage(1).chunk > 0);
    scene.items[1]->pose.position.x = 0;
    MUST(tick(session, mock, scene));
    auto& returned = *scene.items[0];
    CHECK(returned.handle != handle && returned.health == 12 && returned.pose.position.z == 33 && !returned.enabled);
    CHECK(!session.regionUsage(1).state && !session.objectUsage().saved && scene.reloads == 1);
    scene.items[0].reset();
    scene.items[1]->pose.position.x = 20;
    MUST(tick(session, mock, scene));
    scene.items[1]->pose.position.x = 0;
    MUST(tick(session, mock, scene));
    CHECK(!scene.items[0] && session.regionUsage(0).resident && session.regionUsage(0).objects == 0);
    auto def = world;
    def.stateBudget = 1;
    Live limited;
    SceneWorld<Mock, Live, 4, Reader> small;
    CHECK_ERROR(tick(small, mock, limited, def));
    CHECK(!limited.items[0] && !small.usage().resident && !small.objectUsage().bytes);
}

struct BranchReader : Reader {
    Mock files;
    BranchReader() {
        Authoring::WorldRegionData entry{};
        entry.objects = {101, 102, 103};
        entry.cells = {{0, 0}};
        files.files[0] = entry.encode(0, {});
    }
    Status index(Runtime&, auto entries, auto* records) { return Reader::index(files, entries, records); }
    Status begin(Runtime&, const char* path, const auto& file, unsigned char* dest) {
        return Reader::begin(files, path, file, dest);
    }
};
struct BranchScene {
    // A grandchild precedes both its parent and the root in the level.
    static constexpr unsigned ids[]{102, 101, 103, 202, 303};
    int parents[5]{2, -1, 1, -1, -1};
    using Handle = decltype(std::declval<GameObject&>().id());
    Handle handles[5]{};
    unsigned rejectSpawn{~0u}, rejectRelease{~0u}, restored{};
    Scenes::Level currentLevel() const { return {"Map", ids, 5}; }
    unsigned objectCount() const { return 5; }
    unsigned revision() const { return 1; }
    int camera(Runtime&) const { return -1; }
    int parent(unsigned i) const { return parents[i]; }
    auto* object(Runtime& runtime, unsigned i) { return runtime.findObject(handles[i]); }
    Status spawnWorld(Runtime& runtime, unsigned i, bool) {
        CHECK(!handles[i]);
        if (i == rejectSpawn) return fail("Spawn rejected");
        handles[i] = MUST(runtime.createPersistentObject("member"))->id();
        return {};
    }
    Status releaseWorld(Runtime& runtime, unsigned i) {
        if (i == rejectRelease) return fail("Release rejected");
        if (object(runtime, i)) MUST(runtime.destroyObject(handles[i]));
        handles[i] = {};
        return {};
    }
    void restoredWorld(Runtime&, unsigned) { ++restored; }
    bool reserveWorldHandles(unsigned n) { return n == objectCount(); }
    void bindWorldHandles(Runtime&, std::span<const Handle> saved) {
        for (unsigned i = 0; i < saved.size(); ++i) handles[i] = saved[i];
    }
};

void hierarchy() {
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
    BranchScene scene;
    MUST(scene.spawnWorld(runtime, 3, true));
    SceneWorld<Runtime, BranchScene, 4, BranchReader, false> session;
    constexpr unsigned members[]{101, 102, 103, 303}, ranges[]{0, 3, 4};
    constexpr WorldRegion overlap[]{{"a", {}, 11, 12}, {"b", {20, 0, 0}, 11, 12}};
    auto def = world;
    def.regions = overlap;
    def.managed = members;
    def.offsets = ranges;
    def.budget = 512;
    auto get = [&](unsigned i) { return scene.object(runtime, i); };
    auto tick = [&]() -> Status {
        for (unsigned i = 0; i < 8; ++i) {
            auto result = session.update(runtime, scene, {&def, 1});
            if (!result || !session.usage().pending) return result;
        }
        return fail("Hierarchy did not settle");
    };
    MUST(tick());
    CHECK_ERROR(session.follow(103));
    const auto original = session.objectUsage().bytes;
    scene.parents[3] = 2; // The observer is outside the streamed hierarchy.
    CHECK_ERROR(session.follow(101));
    CHECK(!session.tracked(101) && !session.tracked(103) && session.objectUsage().bytes == original);
    scene.parents[3] = -1;
    MUST(session.follow(101));
    CHECK_ERROR(session.follow(101));
    CHECK_ERROR(session.follow(102));
    for (unsigned i : {0, 1, 2}) CHECK(session.find(scene.ids[i]) == get(i));
    MUST(get(0)->addComponent(MeshTint{42}));
    get(0)->transform().position.x = -10; // This wheel is nearer to the old region throughout.
    get(2)->setActive(false);
    get(1)->transform().position.x = 20;
    const auto live = session.objectUsage().bytes;
    scene.rejectRelease = 0;
    CHECK_ERROR(tick());
    CHECK(get(0) && get(1) && get(2) && !get(2)->active() && session.objectUsage().bytes == live);
    scene.rejectRelease = ~0u;
    MUST(tick());
    CHECK(!get(0) && !get(1) && !get(2) && session.objectUsage().saved);
    auto asleep = MUST(runtime.serializeGame());
    scene.restored = 0;
    scene.rejectSpawn = 0;
    get(3)->transform().position.x = 20;
    CHECK_ERROR(tick());
    CHECK(!get(0) && !get(1) && !get(2) && !scene.restored);
    scene.rejectSpawn = ~0u;
    MUST(tick());
    CHECK(scene.restored == 3 && session.regionUsage(1).objects == 4);
    CHECK(get(0)->getComponent<MeshTint>()->rgb == 42 && !get(2)->active());
    auto awake = MUST(runtime.serializeGame());
    for (auto* saved : {&asleep, &awake}) {
        MUST(runtime.deserializeGame(*saved));
        MUST(tick());
        CHECK(session.tracked(102));
        if (saved == &asleep) CHECK(!session.find(102) && !get(0) && !get(1) && !get(2));
        get(3)->transform().position.x = 20;
        MUST(tick());
        CHECK(session.regionUsage(1).objects == 4 && get(0)->getComponent<MeshTint>()->rgb == 42);
        CHECK(get(0)->transform().position.x == -10 && !get(2)->active());
    }
    get(3)->transform().position.x = 10;
    MUST(tick());
    CHECK(session.usage().resident == 2 && session.regionUsage(0).objects == 0);
    auto wheel = get(0)->id(), chassis = get(1)->id(), hub = get(2)->id();
    get(1)->transform().position.x = 0;
    MUST(tick());
    CHECK(session.regionUsage(0).objects == 3 && session.regionUsage(1).objects == 1);
    CHECK(get(0)->id() == wheel && get(1)->id() == chassis && get(2)->id() == hub);
    get(1)->transform().position.x = 20;
    MUST(runtime.destroyObject(get(0)->id()));
    get(3)->transform().position.x = 0;
    MUST(tick());
    CHECK(!get(0) && !get(1) && !get(2) && session.regionUsage(0).objects == 0);
    get(3)->transform().position.x = 20;
    MUST(tick());
    CHECK(!get(0) && get(1) && get(2) && session.regionUsage(1).objects == 3);
    MUST(runtime.destroyObject(get(1)->id()));
    MUST(tick());
    CHECK(!get(1) && !get(2) && session.tracked(101) && session.tracked(103));
}

struct VariableObjects {
    struct Object {
        std::vector<unsigned char> bytes;
        unsigned* captures{};
        Status captureRegion(FixedWriter& out) const {
            ++*captures;
            return out.write(bytes);
        }
        Status restoreRegion(FixedReader& in) { return in.read(bytes); }
    };
    std::optional<Object> items[4];
    unsigned captures[4]{};
    unsigned initial{};
    Object* object(Mock&, unsigned i) { return items[i] ? &*items[i] : nullptr; }
    Status spawnWorld(Mock&, unsigned i, bool authored) {
        auto& obj = items[i].emplace();
        obj.captures = &captures[i];
        obj.bytes.resize(authored ? initial : 0);
        return {};
    }
    Status releaseWorld(Mock&, unsigned i) { items[i].reset(); return {}; }
    void restoredWorld(Mock&, unsigned) {}
};

void journalOverflow() {
    Mock runtime;
    constexpr unsigned order[]{2, 0, 3, 1};
    const auto slots = std::span(order);
    // The first replacement plus its framing occupies 1023, 1024 or
    // 1025 bytes. A following deletion must resume at the correct ordinal.
    for (unsigned length : {1003u, 1004u, 1005u}) {
        VariableObjects scene;
        scene.initial = length;
        detail::WorldObjects objects;
        objects.clear(16384);
        MUST(objects.enter(0, runtime, scene, slots));
        scene.captures[2] = 0;
        scene.items[2]->bytes.assign(length, 1);
        scene.items[0].reset();
        scene.items[1]->bytes[17] = 7;
        MUST(objects.retire(0, runtime, scene, slots));
        CHECK(scene.captures[2] == (length <= 1004 ? 1u : 2u));
        MUST(objects.enter(0, runtime, scene, slots));
        CHECK(scene.items[2]->bytes == std::vector<unsigned char>(length, 1));
        CHECK(!scene.items[0] && scene.items[3]->bytes[17] == 0 && scene.items[1]->bytes[17] == 7);
    }
}

void journalBudget() {
    Mock runtime;
    VariableObjects scene;
    detail::WorldObjects objects;
    constexpr unsigned ids[]{0, 1, 2, 3};
    auto slots = [&](unsigned id) { return std::span(ids).subspan(id, 1); };
    objects.clear(512);
    for (unsigned id : ids) {
        MUST(objects.enter(id, runtime, scene, slots(id)));
        scene.items[id]->bytes.assign(128, 1);
    }
    auto measure = FixedWriter::measure(0);
    const auto resident = objects.usage().bytes;
    CHECK_ERROR(objects.write(measure, runtime, scene, slots, [](unsigned) { return false; }));
    CHECK(objects.usage().bytes == resident && !objects.usage().saved);
    for (auto& item : scene.items) CHECK(item && item->bytes.size() == 128);

    objects.clear(4096);
    scene.initial = 300;
    MUST(objects.enter(0, runtime, scene, slots(0)));
    scene.items[0]->bytes[267] = 7;
    MUST(objects.retire(0, runtime, scene, slots(0)));
    CHECK(objects.usage().saved < 64);
    MUST(objects.enter(0, runtime, scene, slots(0)));
    CHECK(scene.items[0]->bytes.at(267) == 7);
    scene.items[0]->bytes[267] = 0;
    MUST(objects.retire(0, runtime, scene, slots(0)));
    CHECK(!objects.usage().bytes);
    MUST(objects.enter(0, runtime, scene, slots(0)));
    scene.items[0]->bytes.assign(1200, 3);
    MUST(objects.retire(0, runtime, scene, slots(0)));
    CHECK(objects.usage().saved > 1024);
    MUST(objects.enter(0, runtime, scene, slots(0)));
    CHECK(scene.items[0]->bytes == std::vector<unsigned char>(1200, 3));
}

struct BatchObjects {
    static constexpr unsigned count = 257;
    struct Object {
        unsigned health{100};
        mutable std::vector<unsigned char> inventory;
        bool enabled{true}, reject{}, shrink{};
        bool operator==(const Object&) const = default;
        Status captureRegion(FixedWriter& out) const {
            if (reject) return fail("Capture rejected");
            auto status = out.write(health, inventory, enabled);
            if (status && shrink) inventory.clear();
            return status;
        }
        Status restoreRegion(FixedReader& in) { return in.read(health, inventory, enabled); }
    };
    std::vector<std::optional<Object>> items;
    unsigned changedDefault{~0u};
    BatchObjects() : items(count) {}
    Object* object(Mock&, unsigned i) { return items[i] ? &*items[i] : nullptr; }
    Status spawnWorld(Mock&, unsigned i, bool authored) {
        CHECK(!items[i]);
        auto& obj = items[i].emplace();
        if (authored) {
            obj.inventory.assign(160 + i % 128, static_cast<unsigned char>(i));
            if (i == changedDefault) ++obj.health;
        }
        return {};
    }
    Status releaseWorld(Mock&, unsigned i) { items[i].reset(); return {}; }
    void restoredWorld(Mock&, unsigned) {}
};

void journalBatch() {
    Mock runtime;
    BatchObjects scene;
    detail::WorldObjects objects;
    constexpr unsigned count = BatchObjects::count;
    unsigned order[count];
    for (unsigned i = 0; i < count; ++i) order[i] = (37 * i) % count;
    const auto slots = std::span(order);
    objects.clear(256 * 1024);
    MUST(objects.enter(0, runtime, scene, slots));
    const auto defaults = scene.items;
    const auto resident = objects.usage().bytes;
    auto cycle = [&] {
        const auto expected = scene.items;
        MUST(objects.retire(0, runtime, scene, slots));
        for (auto& item : scene.items) CHECK(!item);
        const auto saved = objects.usage().saved;
        CHECK(objects.usage().bytes == saved && objects.bytes(0) == saved);
        MUST(objects.enter(0, runtime, scene, slots));
        CHECK(scene.items == expected);
        CHECK(!objects.usage().saved && objects.usage().bytes == resident);
        CHECK(objects.usage().peak <= objects.usage().budget);
        return saved;
    };
    for (unsigned round = 1; round <= 3; ++round) {
        for (unsigned i : slots) {
            auto& obj = *scene.items[i];
            obj.health -= 1 + (i + round) % 40;
            obj.inventory[139] ^= static_cast<unsigned char>(round);
            obj.enabled = false;
        }
        const auto full = cycle();
        CHECK(full && full < resident / 4);
        for (unsigned i : slots)
            if (i % 2 == 0) scene.items[i] = defaults[i];
        const auto partial = cycle();
        CHECK(partial && partial < full);
        scene.items = defaults;
        CHECK(!cycle());
    }

    const unsigned last = slots.back();
    for (unsigned i : slots) {
        if (i != last && i % 11 == 0) scene.items[i].reset();
        else if (i % 2) scene.items[i]->inventory.resize(37);
        else scene.items[i]->inventory.resize(330, 42);
    }
    const auto expected = scene.items;
    auto region = [&](unsigned id) { CHECK(id == 0); return slots; };
    auto skip = [](unsigned) { return false; };
    std::vector<unsigned char> bytes(objects.usage().budget);
    FixedWriter shortWrite(bytes.data(), FixedWriter::headerSize + 8, 1);
    CHECK_ERROR(objects.write(shortWrite, runtime, scene, region, skip));
    CHECK(objects.usage().bytes == resident && !objects.usage().saved && scene.items == expected);
    FixedWriter out(bytes.data(), unsigned(bytes.size()), 1);
    MUST(objects.write(out, runtime, scene, region, skip));
    FixedReader in(bytes.data(), MUST(out.finish()), 1);
    const unsigned ranges[]{0, count, count};
    auto def = world;
    def.offsets = ranges;
    def.managed = slots;
    BatchObjects restored;
    detail::WorldObjects copy;
    copy.clear(objects.usage().budget);
    MUST(copy.read(in, def));
    MUST(in.finish());
    MUST(copy.enter(0, runtime, restored, slots));
    CHECK(restored.items == expected && scene.items == expected);
    CHECK(!copy.usage().saved && copy.usage().bytes == resident);

    scene.items[last]->reject = true;
    CHECK_ERROR(objects.retire(0, runtime, scene, slots));
    CHECK(objects.usage().bytes == resident && !objects.usage().saved);
    scene.items[last]->reject = false;
    CHECK(scene.items == expected);
    scene.items[last]->shrink = true;
    CHECK_ERROR(objects.retire(0, runtime, scene, slots));
    CHECK(objects.usage().bytes == resident && !objects.usage().saved);
    CHECK(scene.items[last] && scene.items[last]->inventory.empty());
    scene.items[last] = expected[last];
    CHECK(scene.items == expected);
    MUST(objects.retire(0, runtime, scene, slots));
    const auto saved = objects.usage().saved;
    CHECK(saved && saved == objects.usage().bytes);
    scene.changedDefault = last;
    CHECK_ERROR(objects.enter(0, runtime, scene, slots));
    for (auto& item : scene.items) CHECK(!item);
    CHECK(objects.usage().bytes == saved && objects.usage().saved == saved);
    scene.changedDefault = ~0u;
    MUST(objects.enter(0, runtime, scene, slots));
    CHECK(scene.items == expected);
    CHECK(cycle());
}

void observers() {
    Mock mock;
    Live scene;
    SceneWorld<Mock, Live, 4, Reader> session;
    auto def = world;
    constexpr unsigned interests[]{202, 404};
    def.interests = interests;
    MUST(tick(session, mock, scene, def));
    CHECK(scene.items[0] && scene.items[2] && session.usage().resident == 2);
    scene.items[3]->enabled = false;
    MUST(tick(session, mock, scene, def));
    CHECK(scene.items[0] && !scene.items[2]);
    scene.items[1]->enabled = false;
    MUST(tick(session, mock, scene, def));
    CHECK(!scene.items[0] && scene.items[2]);
    constexpr unsigned invalid[]{202, 303};
    def.interests = invalid;
    SceneWorld<Mock, Live, 4, Reader> stale;
    CHECK_ERROR(tick(stale, mock, scene, def));
}

void prediction() {
    Mock mock;
    Live scene;
    SceneWorld<Mock, Live, 4, Reader> session;
    auto def = world;
    constexpr unsigned interests[]{202, 404};
    def.interests = interests;
    def.streaming.maxDistance = 25;
    def.streaming.teleportDistance = 10;
    scene.items[3]->enabled = false;
    MUST(tick(session, mock, scene, def));
    auto move = [&](float x) {
        scene.items[1]->pose.position = {x, 0, 500 * x}; // 2D ignores depth
        MUST(session.update(mock, scene, {&def, 1}, 1.f / 32));
    };
    move(1);
    CHECK(session.regionUsage(1).pending && !scene.items[2]);
    move(2);
    CHECK(session.regionUsage(1).prepared && !session.regionUsage(1).resident && !scene.items[2]);
    CHECK(session.regionUsage(1).chunk && session.regionUsage(1).objects == 0);
    CHECK(MUST(session.navigation()) == 4); // no early topology changes
    move(16);                               // jump, demand remains authoritative and consumes the warm region
    CHECK(session.usage().hits == 1 && !scene.items[0] && scene.items[2]);
    move(1);
    move(1);
    CHECK(scene.items[0] && !scene.items[2] && !session.usage().prepared);
    scene.items[1]->enabled = false;
    scene.items[3]->enabled = true;
    scene.items[3]->pose.position.x = 3;
    move(1);
    CHECK(!session.usage().pending && !session.usage().prepared); // a new actor is not movement
    scene.items[3]->pose.position.x = 4;
    move(1);
    CHECK(session.regionUsage(1).pending);
    move(1);
    CHECK(!session.usage().prepared && session.usage().cancelled == 1);

    // With only the fallback camera a jump must not queue the intervening path.
    Scenes camera;
    auto other = world;
    other.flat = false;
    other.focusId = 0;
    other.streaming = def.streaming;
    camera.objects[1].pose.position.x = -100;
    Session follow;
    MUST(follow.update(mock, camera, {&other, 1}, 1.f / 32));
    camera.objects[1].pose.position.x = 1;
    MUST(follow.update(mock, camera, {&other, 1}, 1.f / 32));
    MUST(follow.update(mock, camera, {&other, 1}, 1.f / 32));
    CHECK(follow.regionUsage(0).resident && !follow.usage().prepared && !follow.usage().cancelled);
}

void splitScreenPrediction() {
    Mock mock;
    Live scene;
    SceneWorld<Mock, Live, 4, Reader> session;
    auto def = world;
    constexpr unsigned interests[]{202, 404};
    def.interests = interests;
    def.streaming.maxDistance = 25;
    auto step = [&](float first, float second) {
        scene.items[1]->pose.position.x = first;
        scene.items[3]->pose.position.x = second;
        MUST(session.update(mock, scene, {&def, 1}, 0.05f));
    };
    step(-10, 52);
    CHECK(!session.usage().pending);
    step(-9, 44);
    CHECK(session.regionUsage(1).pending && !session.regionUsage(0).pending);
    step(-8, 36);
    CHECK(session.regionUsage(1).prepared && !scene.items[2] && !scene.items[0]);
    step(-7, 24);
    CHECK(session.usage().hits == 1 && scene.items[2] && !scene.items[0]);
    CHECK(session.regionUsage(0).pending && session.usage().forecastBytes == mock.files[0].size());
}

void bindings() {
    Mock mock;
    for (bool reverse : {false, true}) {
        Scenes scene;
        unsigned a = reverse ? 0 : 2, b = 2 - a;
        if (reverse) std::swap(scene.order[0], scene.order[2]);
        scene.objects[1].pose.position.z = 100; // ignored for 2D focus
        Session session;
        MUST(session.update(mock, scene, {&world, 1}));
        CHECK(session.usage().pending && !scene.objects[a].active && !scene.objects[b].active);
        MUST(tick(session, mock, scene));
        CHECK(scene.objects[a].active && scene.objects[1].active && !scene.objects[b].active);
        unsigned seen = 0;
        session.each([&](unsigned id, const auto& chunk) {
            CHECK(id == 0 && chunk.object(0) == 101 && chunk.triangleCount() == 4);
            ++seen;
        });
        CHECK(seen == 1);
        Physics::NavTriangle triangles[4];
        CHECK(MUST(session.navigation()) == 4 && MUST(session.navigation(triangles)) == 4);
        CHECK_ERROR(session.navigation(std::span(triangles).first(3)));
        CHECK(triangles[1].adjacent[0] == 2);
        scene.objects[1].pose.position.x = 20;
        MUST(tick(session, mock, scene));
        CHECK(!scene.objects[a].active && scene.objects[1].active && scene.objects[b].active);
        CHECK(session.usage().evicted == 1 && session.usage().loaded == 2 && session.usage().peak <= world.budget);
    }
}

void camera() {
    Mock mock;
    Scenes scene;
    auto def = world;
    def.flat = false;
    def.focusId = 0;
    Session session;
    MUST(tick(session, mock, scene, def));
    CHECK(scene.objects[2].active && !scene.objects[0].active);
    scene.objects[1].pose.position.z = 20;
    MUST(tick(session, mock, scene, def));
    CHECK(!scene.objects[2].active && !scene.objects[0].active);
    scene.view = -1;
    MUST(tick(session, mock, scene, def));
    CHECK(!scene.objects[2].active && scene.objects[0].active);
    Scenes other;
    other.name = "Other";
    Session ignored;
    MUST(tick(ignored, mock, other));
    CHECK(!ignored.usage().used && other.objects[0].active && other.objects[2].active);
}

void reload() {
    Mock mock;
    Scenes scenes;
    Session session;
    MUST(tick(session, mock, scenes));
    CHECK(scenes.objects[2].active && !scenes.objects[0].active);
    std::swap(scenes.order[0], scenes.order[2]);
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!scenes.objects[2].active && scenes.objects[0].active);
    scenes.name = "Other";
    scenes.objects[2].active = true;
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!session.usage().used && scenes.objects[0].active && scenes.objects[2].active);
    scenes.name = "Map";
    ++scenes.version;
    MUST(session.update(mock, scenes, {&world, 1}));
    CHECK(session.usage().pending);
    scenes.name = "Other";
    ++scenes.version;
    MUST(tick(session, mock, scenes));
    CHECK(!session.usage().pending && !session.usage().used);
}

void invalid() {
    Mock mock;
    Scenes scenes;
    auto reject = [&](const WorldDefinition& def) {
        Session session;
        CHECK_ERROR(tick(session, mock, scenes, def));
        CHECK(!session.usage().used && scenes.objects[0].active && scenes.objects[2].active);
    };
    auto def = world;
    scenes.order[1] = 101;
    reject(def);
    scenes.order[1] = 202;
    def.focusId = 101;
    reject(def);
    def.focusId = 404;
    reject(def);
    def = world;
    constexpr unsigned duplicate[]{101, 101}, missing[]{101, 404}, unordered[]{0, 3, 2};
    def.managed = duplicate;
    reject(def);
    def.managed = missing;
    reject(def);
    def = world;
    def.offsets = unordered;
    reject(def);
    def.offsets = {};
    reject(def);
    const WorldDefinition repeated[]{world, world};
    Session other;
    CHECK_ERROR(other.update(mock, scenes, repeated));
    for (auto offset : {0u, 32u, 36u}) {
        Session session;
        mock.files[0][offset] ^= 1;
        CHECK_ERROR(tick(session, mock, scenes));
        CHECK(!session.usage().resident && !session.usage().pending && !scenes.objects[2].active);
        mock.files[0][offset] ^= 1;
        MUST(tick(session, mock, scenes));
        CHECK(session.usage().resident == 1 && scenes.objects[2].active);
    }
}
} // namespace
int main() {
    nativeArchive();
    lifecycle();
    hierarchy();
    journalBudget();
    journalOverflow();
    journalBatch();
    observers();
    prediction();
    splitScreenPrediction();
    bindings();
    camera();
    reload();
    invalid();
}
