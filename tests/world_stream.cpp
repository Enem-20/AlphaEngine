#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/RegionAssets.hpp>
#include <Alpha/Engine/WorldAssets.hpp>
#include <chrono>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;

namespace {
static_assert(Alpha::Engine::detail::ScanlineClock::lines(0) == 0);
static_assert(Alpha::Engine::detail::ScanlineClock::lines(65) == 2);
static_assert(Alpha::Engine::detail::ScanlineClock::lines(~0u) == 65535);
static_assert(Alpha::Engine::detail::ScanlineClock::elapsed(65534, 3) == 5);
constexpr WorldRegion map[]{
    {"west.bin", {0,0,0}, 6, 9},
    {"east.bin", {10,0,0}, 6, 9},
    {"north.bin", {0,0,20}, 4, 5},
};
struct Events {
    unsigned enters{}, leaves{}, mask{};
    bool reject{};
    RegionHooks hooks() {
        return {this,
            [](void* p, unsigned id, std::span<const unsigned char> contents) -> Status {
                auto& self = *static_cast<Events*>(p);
                if (self.reject) return fail("Rejected activation");
                CHECK(!(self.mask & (1u << id)) && contents.size() == 64);
                CHECK(contents.front() == id + 1 && contents.back() == id + 1);
                self.mask |= 1u << id;
                ++self.enters;
                return {};
            },
            [](void* p, unsigned id) {
                auto& self = *static_cast<Events*>(p);
                CHECK(self.mask & (1u << id));
                self.mask &= ~(1u << id);
                ++self.leaves;
            }};
    }
};

Status settle(auto& stream, auto& runtime, Vec3 eye) {
    for (unsigned tries = 0; tries < 10000; ++tries) {
        auto status = stream.update(runtime, eye);
        if (!status || !stream.usage().pending) return status;
        std::this_thread::yield();
    }
    return fail("Streaming stalled");
}

struct Delayed {
    bool wait{};
    static inline bool ready{true};
    bool available() const { return ready; }
    static inline bool failed{};
    static inline bool rejectEast{};
    Status index(auto&, auto regions, auto* records) {
        for (unsigned i = 0; i < regions.size(); ++i) records[i].bytes = 64;
        return {};
    }
    Status begin(auto&, const char* file, const auto&, unsigned char* dest) {
        if (rejectEast && file[0] == 'e') return fail("Read queue unavailable");
        std::memset(dest, file[0] == 'w' ? 1 : file[0] == 'e' ? 2 : 3, 64);
        wait = true;
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*) {
        if (failed) return fail("CRC");
        if (wait) { wait = false; return false; }
        return true;
    }
    void finish() {}
};

struct AssetProbe {
    unsigned loaded{}, released{}, inFlight{}, mask{};
    bool reject{}, slow{};
    void* context{};
    bool (*select)(void*, const char*){};
    bool request(const char* path) { return select && select(context, path); }
    struct Loader {
        AssetProbe* owner{};
        Status bind(AssetProbe& probe, const WorldAssetPlan&) {
            owner = &probe;
            return {};
        }
        Status attach(void* context, bool (*select)(void*, const char*)) {
            owner->context = context;
            owner->select = select;
            return {};
        }
        void detach() { owner->select = nullptr; }
        Status begin(const WorldAsset& asset) {
            unsigned bit = 1u << (asset.path[0] - 'a');
            CHECK(!owner->inFlight && !(owner->mask & bit));
            owner->inFlight = bit;
            return {};
        }
        Result<bool> poll(const WorldAsset&, bool cancelled) {
            if (owner->reject) return fail("Decoder failed");
            if (owner->slow) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (!cancelled) {
                owner->mask |= owner->inFlight;
                ++owner->loaded;
            }
            owner->inFlight = 0;
            return true;
        }
        void finish() { owner->inFlight = 0; }
        void close() { CHECK(!owner->inFlight && !owner->mask); }
        Status release(const WorldAsset& asset) {
            unsigned bit = 1u << (asset.path[0] - 'a');
            if (owner->mask & bit) ++owner->released;
            owner->mask &= ~bit;
            return {};
        }
    };
};

void demand() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 16},
                                  {"c", WorldAssetKind::Detail, 16}};
    AssetProbe probe;
    AssetStream<AssetProbe, 3, AssetProbe::Loader> stream;
    CHECK_ERROR(stream.open(probe, files, 32, 32, {.operationsPerFrame = 0}));
    MUST(stream.open(probe, files, 32, 32, {.operationsPerFrame = 1}));
    CHECK(stream.request("missing") == AssetState::Unknown);
    auto tick = [&](unsigned priority = 0) {
        stream.request("a", 2);
        stream.request("b", 1);
        if (priority) stream.request("c", priority);
        stream.update();
        CHECK(stream.usage().operations <= 1 && stream.usage().peakRam <= 32 && stream.usage().peakVram <= 32);
    };
    tick();
    CHECK(probe.inFlight == 1);
    tick(3); // preempt a low priority transfer
    CHECK(!probe.inFlight && !probe.mask && stream.usage().cancelled == 1);
    for (unsigned i = 0; i < 5; ++i) tick(3);
    CHECK(probe.mask == 5 && stream.status("b") == AssetState::Queued);
    for (unsigned i = 0; i < 4; ++i) tick();
    CHECK(probe.mask == 3 && stream.status("c") == AssetState::Unknown);
    stream.update();
    CHECK(stream.usage().ram == 16);
    stream.update();
    CHECK(!stream.usage().ram && !stream.usage().waiting && !probe.mask);
    stream.close();

    MUST(stream.open(probe, files, 48, 48, {.operationsPerFrame = 3, .microsecondsPerFrame = 250}));
    probe.slow = true;
    for (int i = 0; i < 2; ++i) {
        stream.request("a", 2);
        stream.request("c");
        stream.update();
    }
    CHECK(probe.mask == 1 && !probe.inFlight && stream.usage().operations == 1); // time limit
    probe.slow = false;
    stream.request("c");
    stream.update();
    CHECK(probe.inFlight == 4);
    probe.reject = true;
    stream.request("c");
    stream.update();
    CHECK(stream.status("c") == AssetState::Failed && !stream.usage().ram && !probe.inFlight);
    stream.close();
}

void singleSlotPriority() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 16},
                                  {"c", WorldAssetKind::Detail, 16}};
    AssetProbe probe;
    AssetStream<AssetProbe, 1, AssetProbe::Loader> stream;
    MUST(stream.open(probe, files, 64, 64, {.operationsPerFrame = 2}));
    for (int i = 0; i < 2; ++i) {
        stream.request("a");
        stream.update();
    }
    CHECK(probe.mask == 1);
    stream.request("a");
    stream.request("b", 2);
    CHECK(stream.request("c", 3) == AssetState::Queued);
    stream.update();
    CHECK(!probe.mask && probe.inFlight == 4 && stream.usage().operations == 2); // evict and start
    stream.request("c", 3);
    stream.request("a");
    stream.update();
    CHECK(probe.mask == 4 && !probe.inFlight && stream.usage().operations == 1);
    for (int i = 0; i < 2; ++i) {
        stream.request("b", 4); // same result when the new key is submitted first
        stream.request("c", 3);
        stream.update();
    }
    CHECK(probe.mask == 2 && !probe.inFlight && stream.usage().peakRam == 16);
    stream.close();
}

void idleRetention() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 16},
                                  {"c", WorldAssetKind::Detail, 16}};
    AssetProbe probe;
    AssetStream<AssetProbe, 2, AssetProbe::Loader> stream;
    MUST(stream.open(probe, files, 32, 32));
    auto request = [&](const char* key) {
        stream.request(key);
        stream.update();
        CHECK(stream.usage().peakRam <= 32 && stream.usage().peakVram <= 32);
    };
    request("a");
    request("a");
    request("b");
    request("b");
    CHECK(stream.usage().cached == 1 && probe.mask == 3);
    request("a");
    CHECK(stream.usage().cacheHits == 1 && probe.loaded == 2);
    request("c"); // b is the least recently used
    CHECK(probe.inFlight == 4 && probe.mask == 1 && stream.usage().evictions == 1);
    request("c");
    CHECK(probe.mask == 5 && stream.status("b") == AssetState::Unknown);
    stream.update();
    CHECK(!probe.mask && !stream.usage().ram && !stream.usage().cached);
}

void regionHandoff() {
    // Even a one-slot world can reuse shared assets after retiring a chunk.
    // Keep "c" in particular: it comes after the new dependency in key order.
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 16},
                                  {"c", WorldAssetKind::Model, 16}};
    constexpr unsigned keys[]{0, 2, 1, 2}, offsets[]{0, 2, 4, 4};
    for (unsigned budget : {32u, 48u}) {
        WorldAssetPlan plan{files, keys, offsets, budget, 48, {.operationsPerFrame = 1}};
        AssetProbe probe;
        Events events;
        WorldAssets<1, AssetProbe::Loader> assets;
        WorldStream<1, Delayed> stream;
        MUST(assets.open(probe, plan, 3));
        MUST(stream.open(probe, map, events.hooks(), 96, assets.stage()));
        MUST(settle(stream, probe, {}));
        CHECK(probe.mask == 5);
        MUST(settle(stream, probe, {10, 0, 0}));
        CHECK(probe.loaded == 3 && assets.usage().cacheHits == 1);
        CHECK(assets.usage().cached == (budget == 48) && assets.usage().peakRam == budget);
        CHECK(assets.regionUsage(1).ram == 32 && !assets.regionUsage(0).ram);
        MUST(settle(stream, probe, {}));
        CHECK(assets.usage().cacheHits == (budget == 48 ? 3u : 2u));
        CHECK(assets.usage().evictions == (budget == 48 ? 0u : 2u));
        CHECK(probe.loaded == (budget == 48 ? 3u : 4u));
        MUST(settle(stream, probe, {100, 0, 0}));
        CHECK(!probe.mask && !assets.usage().ram && !assets.usage().cached);
        MUST(settle(stream, probe, {}));
        MUST(settle(stream, probe, {10, 0, 0}));
        stream.close();
        CHECK(!probe.mask && probe.loaded == probe.released && !assets.usage().ram);
    }
}

void regionDetails() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Model, 16}, {"b", WorldAssetKind::Detail, 16},
                                  {"c", WorldAssetKind::Texture, 16}};
    constexpr unsigned keys[]{0, 1, 2}, offsets[]{0, 2, 3, 3};
    WorldAssetPlan plan{files, keys, offsets, 32, 32, {.operationsPerFrame = 1}};
    AssetProbe probe;
    Events events;
    WorldAssets<2, AssetProbe::Loader> assets;
    WorldStream<2, Delayed> stream;
    MUST(assets.open(probe, plan, 3));
    MUST(stream.open(probe, map, events.hooks(), 160, assets.stage()));
    MUST(settle(stream, probe, {}));
    CHECK(probe.mask == 1 && !probe.inFlight && probe.request("a") && probe.request("external"));
    CHECK(!probe.request("b"));
    MUST(stream.update(probe, {}));
    CHECK(probe.inFlight == 2 && !probe.request("b"));
    MUST(stream.update(probe, {}));
    CHECK(probe.request("b") && assets.usage().details == 1 && assets.regionUsage(0).ram == 32);
    MUST(settle(stream, probe, {5, 0, 0})); // mandatory texture evicts finer model
    CHECK(events.mask == 3 && probe.mask == 5 && !probe.request("b"));
    MUST(stream.update(probe, {5, 0, 0}));
    CHECK(!probe.inFlight && assets.usage().ram == 32);
    MUST(settle(stream, probe, {}));
    CHECK(!probe.request("b"));
    MUST(stream.update(probe, {}));
    CHECK(probe.inFlight == 2);
    MUST(settle(stream, probe, {0, 0, 20})); // abandon optional I/O on teleport
    CHECK(events.mask == 4 && !probe.inFlight && !probe.mask && !assets.usage().ram);
    MUST(settle(stream, probe, {}));
    CHECK(!probe.request("b"));
    MUST(stream.update(probe, {200, 0, 0})); // leave before the first optional read
    MUST(stream.update(probe, {200, 0, 0}));
    CHECK(!probe.inFlight && !assets.usage().waiting && !assets.usage().ram);
    stream.close();
    assets.close();
    CHECK(!probe.select);
}

void budgets() {
    constexpr WorldAsset files[]{
        {"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 32}, {"c", WorldAssetKind::Texture, 16}};
    constexpr unsigned keys[]{0, 1, 0, 2}, offsets[]{0, 2, 4, 4};
    WorldAssetPlan plan{files, keys, offsets, 80, 64};
    AssetProbe probe;
    WorldAssets<2, AssetProbe::Loader> assets;
    WorldStream<2, Delayed> stream;
    Events events;
    auto begin = [&] {
        MUST(assets.open(probe, plan, 3));
        MUST(stream.open(probe, map, events.hooks(), 160, assets.stage()));
    };
    begin();
    MUST(settle(stream, probe, {5, 0, 0}));
    CHECK(events.mask == 3 && probe.mask == 7 && probe.loaded == 3);
    CHECK(assets.usage().peakRam == 64 && assets.usage().peakVram == 64);
    MUST(settle(stream, probe, {10, 0, 0}));
    CHECK(probe.mask == 5 && assets.usage().ram == 32 && probe.released == 1);
    stream.close();
    CHECK(!probe.mask && !assets.usage().ram && probe.released == 3);
    assets.close();

    plan.vramBudget = 48;
    begin();
    MUST(settle(stream, probe, {5, 0, 0}));
    CHECK(events.mask == 1 && probe.mask == 3);
    MUST(settle(stream, probe, {6, 0, 0}));
    CHECK(events.mask == 2 && probe.mask == 5);
    stream.close();
    assets.close();
    plan.ramBudget = 48;
    plan.vramBudget = 80;
    begin();
    MUST(settle(stream, probe, {5, 0, 0}));
    CHECK(events.mask == 1 && probe.mask == 3 && assets.usage().peakRam == 48);
    MUST(settle(stream, probe, {50, 0, 0}));
    for (unsigned n = 0; n < 6 && !probe.inFlight; ++n)
        MUST(stream.update(probe, {}));
    CHECK(probe.inFlight && !events.mask && stream.view(0).empty());
    MUST(settle(stream, probe, {50, 0, 0}));
    CHECK(!probe.inFlight && !probe.mask && !assets.usage().ram && stream.usage().cancelled == 1);
    probe.reject = true;
    CHECK_ERROR(settle(stream, probe, {}));
    CHECK(!events.mask && !assets.usage().ram && !stream.usage().pending);
    probe.reject = false;
    events.reject = true;
    CHECK_ERROR(settle(stream, probe, {}));
    CHECK(!events.mask && !probe.mask && !assets.usage().ram);
    for (unsigned n = 0; n < 6 && !probe.inFlight; ++n)
        MUST(stream.update(probe, {}));
    CHECK(probe.inFlight);
    stream.close();
    CHECK(!probe.inFlight && !assets.usage().ram);
    assets.close();
    plan.ramBudget = 47;
    CHECK_ERROR(assets.open(probe, plan, 3));
    plan.ramBudget = 80;
    constexpr unsigned wrong[]{0, 0, 0, 2};
    plan.indices = wrong;
    CHECK_ERROR(assets.open(probe, plan, 3));
}

void prediction() {
    int runtime{};
    Events events;
    WorldStream<2, Delayed> stream;
    WorldStreamPolicy policy{.maxDistance = 16, .transitionsPerFrame = 1};
    auto step = [&](Vec3 eye, Vec3 velocity) {
        MUST(stream.update(runtime, eye, velocity));
        CHECK(stream.usage().transitions <= policy.transitionsPerFrame);
        CHECK(stream.usage().peak <= stream.usage().budget);
    };
    auto drive = [&](Vec3 eye, Vec3 velocity) {
        for (unsigned n = 0; n < 16; ++n) {
            step(eye, velocity);
            if (!stream.usage().pending) return;
        }
        CHECK(false);
    };
    constexpr Vec3 east{32, 0, 0}, west{-32, 0, 0};
    MUST(stream.open(runtime, map, events.hooks(), 160, nullptr, policy));
    drive({}, east);
    // The forecast reaches beyond the destination. The first crossed region
    // must be ready without publishing its bytes or running ECS hooks yet.
    CHECK(events.mask == 1 && stream.prepared(1) && stream.bytes(1) == 64);
    CHECK(stream.view(1).empty() && stream.usage().prepared == 1 && stream.usage().resident == 1);
    unsigned mask = 0;
    stream.each([&](unsigned id, auto) { mask |= 1u << id; });
    CHECK(mask == 1);
    Delayed::ready = false;
    step({4, 0, 0}, east);
    CHECK(events.mask == 3 && stream.usage().hits == 1 && !stream.usage().pending);
    Delayed::ready = true;
    drive({}, {});
    CHECK(events.mask == 1);
    drive({}, east);
    const auto leaves = events.leaves;
    drive({}, west);
    CHECK(!stream.prepared(1) && stream.usage().discarded == 1 && events.leaves == leaves);

    // Direction reverses twice before the first I/O completes. Once
    // cancellation has started, its result must never be resurrected.
    step({}, east);
    CHECK(stream.pending(1));
    step({}, west);
    step({}, east);
    CHECK(stream.usage().cancelled == 1 && !stream.prepared(1) && stream.pending(1));
    Delayed::failed = true;
    step({}, east);
    CHECK(stream.usage().prefetchErrors == 1 && events.mask == 1 && !stream.usage().pending);
    MUST(stream.update(runtime, {4, 0, 0}));
    CHECK_ERROR(stream.update(runtime, {4, 0, 0}));
    Delayed::failed = false;
    drive({}, east);
    CHECK(stream.prepared(1));
    // Another observer's real position always outranks a prediction.
    WorldObserver players[]{stream.predict({}, east), {{0, 0, 20}}};
    for (unsigned n = 0; n < 5; ++n)
        MUST(stream.updateObservers(runtime, players));
    CHECK(events.mask == 5 && !stream.prepared(1));
    step({500, 0, 0}, {});
    CHECK(stream.usage().resident == 1 && stream.usage().pending);
    step({500, 0, 0}, {});
    CHECK(!stream.usage().resident && !stream.usage().pending && !events.mask);
    stream.close();

    MUST(stream.open(runtime, map, events.hooks(), 80, nullptr, policy));
    drive({}, east);
    CHECK(events.mask == 1 && !stream.usage().prepared);
    stream.close();
    policy.maxDistance = 1;
    MUST(stream.open(runtime, map, events.hooks(), 160, nullptr, policy));
    drive({}, east);
    CHECK(!stream.usage().prepared);
    stream.close();
    policy.maxDistance = 16;
    policy.lookAheadSeconds = 0;
    MUST(stream.open(runtime, map, events.hooks(), 160, nullptr, policy));
    drive({}, east);
    CHECK(events.mask == 1 && !stream.usage().prepared && !stream.usage().pending);
    stream.close();
    policy.transitionsPerFrame = 0;
    CHECK_ERROR(stream.open(runtime, map, {}, 160, nullptr, policy));
}

void forecastPriority() {
    int runtime{};
    Events events;
    WorldStream<3, Delayed> stream;
    MUST(stream.open(runtime, map, events.hooks(), 224, nullptr, {.maxDistance = 25, .prefetchSlots = 2}));
    MUST(settle(stream, runtime, {}));
    WorldObserver players[]{stream.predict({}, {32, 0, 0}), stream.predict({}, {0, 0, 40})};
    Delayed::rejectEast = true;
    MUST(stream.updateObservers(runtime, players));
    CHECK(stream.usage().prefetchErrors == 1 && stream.usage().pending);
    Delayed::rejectEast = false;
    MUST(stream.updateObservers(runtime, players, false));
    CHECK(stream.pending(2)); // failed begin must not strand other predictions
    // New demand preempts a still valid forecast before it acquires dependencies.
    players[0] = {{10, 0, 0}};
    MUST(stream.updateObservers(runtime, players));
    MUST(stream.updateObservers(runtime, players, false));
    CHECK(stream.usage().cancelled == 1 && stream.pending(1) && !stream.prepared(2));
    for (unsigned i = 0; i < 8; ++i)
        MUST(stream.updateObservers(runtime, players, false));
    CHECK(events.mask == 3 && stream.prepared(2) && !stream.usage().pending);
    stream.close();
    CHECK(!events.mask);
}

void predictedAssets() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Texture, 16}, {"b", WorldAssetKind::Model, 32}};
    constexpr unsigned keys[]{0, 0, 1}, offsets[]{0, 1, 3, 3};
    WorldAssetPlan plan{files, keys, offsets, 48, 48};
    AssetProbe probe;
    WorldAssets<2, AssetProbe::Loader> assets;
    WorldStream<2, Delayed> stream;
    Events events;
    MUST(assets.open(probe, plan, 3));
    MUST(stream.open(probe, map, events.hooks(), 160, assets.stage()));
    auto step = [&] { MUST(stream.update(probe, {}, {16, 0, 0})); };
    for (unsigned n = 0; n < 12 && probe.inFlight != 2; ++n)
        step();
    CHECK(events.mask == 1 && probe.mask == 1 && probe.inFlight == 2);
    MUST(settle(stream, probe, {0, 0, 20}));
    CHECK(events.mask == 4 && !probe.inFlight && !probe.mask && !assets.usage().ram);
    for (unsigned n = 0; n < 14 && !stream.prepared(1); ++n)
        step();
    CHECK(stream.prepared(1) && probe.mask == 3 && assets.usage().peakVram == 48);
    CHECK(events.mask == 1 && assets.usage().peakRam == 48);
    stream.close();
    CHECK(!events.mask && !probe.mask && !assets.usage().ram && !assets.usage().vram);
    assets.close();

    // Each region fits separately. A forecast may not evict the active region
    // to fit its dependencies, even with a free slot and enough chunk bytes.
    constexpr unsigned separate[]{0, 1}, split[]{0, 1, 2, 2};
    for (auto ram : {32u, 48u}) {
        plan = {files, separate, split, ram, 80u - ram};
        MUST(assets.open(probe, plan, 3));
        MUST(stream.open(probe, map, events.hooks(), 160, assets.stage()));
        for (unsigned n = 0; n < 12; ++n) step();
        CHECK(events.mask == 1 && probe.mask == 1 && !stream.usage().prepared && !stream.usage().pending);
        MUST(settle(stream, probe, {6, 0, 0}));
        CHECK(events.mask == 2 && probe.mask == 2);
        CHECK(assets.usage().peakRam == 32 && assets.usage().peakVram == 32);
        stream.close();
        assets.close();
    }
}

void deadline() {
    int runtime{};
    Events events;
    WorldStream<2, Delayed> stream;
    auto hooks = events.hooks();
    hooks.retire = [](void*, unsigned) -> Status {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return {};
    };
    MUST(stream.open(runtime, map, hooks, 160, nullptr, {.transitionsPerFrame = 3, .microsecondsPerFrame = 250}));
    MUST(settle(stream, runtime, {5, 0, 0}));
    CHECK(events.mask == 3);
    // A slow retirement finishes, but a second retirement or starting a read
    // must wait for a new time slice. Each update can make forward progress.
    for (unsigned left : {1u, 0u}) {
        MUST(stream.update(runtime, {0, 0, 20}));
        CHECK(stream.usage().transitions == 1 && stream.usage().resident == left);
        CHECK(stream.usage().pending && !stream.pending(2));
    }
    MUST(stream.update(runtime, {0, 0, 20}));
    CHECK(stream.pending(2));
    MUST(settle(stream, runtime, {0, 0, 20}));
    CHECK(events.mask == 4 && !stream.usage().pending);
}

void simulated() {
    int runtime{};
    Events ev;
    WorldStream<2,Delayed> stream;
    CHECK(!stream.open(runtime, map, ev.hooks(), 64));
    constexpr WorldRegion invalid[]{{"../invalid.bin", {}, 3, 4}};
    CHECK(!stream.open(runtime, invalid));
    MUST(stream.open(runtime, map, ev.hooks(), 160));
    const auto tableBytes = stream.usage().used;
    Delayed::ready = false;
    MUST(stream.update(runtime, {}));
    CHECK(stream.usage().pending && stream.usage().used == tableBytes);
    Delayed::ready = true;
    MUST(stream.update(runtime, {}));
    CHECK(stream.usage().pending && stream.view(0).empty());
    MUST(settle(stream, runtime, {10,0,0}));
    CHECK(stream.usage().cancelled == 1 && ev.enters == 1 && ev.mask == 2);
    MUST(settle(stream, runtime, {5,0,0}));
    CHECK(ev.mask == 3 && stream.usage().resident == 2 && stream.usage().peak <= 160);
    MUST(settle(stream, runtime, {7,0,0}));
    CHECK(ev.mask == 3);
    MUST(settle(stream, runtime, {10,0,0}));
    CHECK(ev.mask == 2 && stream.usage().evicted == 1);
    ev.reject = true;
    CHECK(!settle(stream, runtime, {5,0,0}));
    CHECK(ev.mask == 2 && stream.usage().resident == 1 && !stream.usage().pending);
    ev.reject = false;
    Delayed::failed = true;
    CHECK(!settle(stream, runtime, {5,0,0}));
    CHECK(ev.mask == 2 && stream.view(0).empty());
    Delayed::failed = false;
    MUST(settle(stream, runtime, {5,0,0}));
    CHECK(ev.mask == 3);
    stream.close();
    CHECK(!ev.mask && ev.enters == ev.leaves && !stream.usage().used);
    MUST(stream.open(runtime, map, ev.hooks(), 80));
    MUST(settle(stream, runtime, {5,0,0}));
    CHECK(ev.mask == 1);
    MUST(settle(stream, runtime, {6,0,0}));
    CHECK(ev.mask == 2 && stream.usage().peak <= 80);
    stream.close();
}
}

int main() {
    demand();
    singleSlotPriority();
    idleRetention();
    regionHandoff();
    regionDetails();
    budgets();
    simulated();
    prediction();
    forecastPriority();
    predictedAssets();
    deadline();
    const auto root = std::filesystem::absolute("world-test-assets");
    std::filesystem::create_directories(root);
    for (unsigned i = 0; i < 3; ++i)
        std::ofstream(root/map[i].path, std::ios::binary) << std::string(64,char(i+1));
    Config config{.workers = 2, .headless = true};
    config.assetRoot = root;
    auto runtime = MUST(Runtime::create(config));
    Events events;
    constexpr static unsigned both[]{0,1}, west[]{0};
    constexpr static RegionAsset keys[]{{"shared.mat", both}, {"west.mat", west}};
    auto hooks = events.hooks();
    hooks.retire = [](void* context, unsigned id) -> Status {
        if (id == 0 && static_cast<Events*>(context)->reject) return fail("Not ready to retire");
        return {};
    };
    RegionAssets owner(runtime, keys, hooks);
    auto cache = runtime.resources();
    const auto shared = MUST(cache.emplace<unsigned>("shared.mat", 9u));
    const auto unique = MUST(cache.emplace<unsigned>("west.mat", 8u));
    const auto global = MUST(cache.emplace<unsigned>("permanent", 7u));
    WorldStream<2> stream;
    MUST(stream.open(runtime, map, owner.hooks(), 160));
    MUST(settle(stream, runtime, {5,0,0}));
    CHECK(events.mask == 3);
    events.reject = true;
    CHECK_ERROR(settle(stream, runtime, {10,0,0}));
    CHECK(events.mask == 3 && cache.get(unique) && cache.get(shared));
    events.reject = false;
    MUST(settle(stream, runtime, {10,0,0}));
    CHECK(!cache.get(unique) && cache.get(shared));
    MUST(settle(stream, runtime, {0,0,20}));
    CHECK(events.mask == 4 && !cache.get(shared) && cache.get(global) && !owner.failures());
    events.reject = true;
    const auto rejected = MUST(cache.emplace<unsigned>("shared.mat", 10u));
    CHECK(!settle(stream, runtime, {10,0,0}));
    CHECK(!cache.get(rejected) && cache.get(global) && !owner.failures());
    events.reject = false;
    std::ofstream(root/map[1].path, std::ios::binary) << "truncated";
    CHECK(!settle(stream, runtime, {10,0,0}));
    CHECK(events.mask == 0);
    MUST(stream.update(runtime, {}));
    stream.close();
    CHECK(events.enters == events.leaves && !stream.usage().used);
    // The second-closest region is too big to coexist with the nearest one.
    constexpr WorldRegion mixed[]{
        {"west.bin", {}, 3, 4}, {"north.bin", {1,0,0}, 3, 4}, {"east.bin", {2,0,0}, 3, 4}
    };
    MUST(stream.open(runtime, mixed, {}, 96));
    MUST(settle(stream, runtime, {}));
    CHECK(stream.view(0).size() == 64 && stream.view(1).empty() && stream.view(2).size() == 9);
    stream.close();
    MUST(runtime.shutdown());
}
