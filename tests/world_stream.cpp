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

template<bool Varied> struct DelayedReader {
    bool wait{};
    static inline bool ready{true};
    bool available() const { return ready; }
    static inline bool failed{};
    static inline bool rejectEast{};
    Status index(auto&, auto regions, auto* records) {
        for (unsigned i = 0; i < regions.size(); ++i) records[i].bytes = Varied && i == 1 ? 96 : 64;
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
using Delayed = DelayedReader<false>;
using Uneven = DelayedReader<true>;

// Simulate independent reads without relying on host scheduling or timeouts.
struct Controlled {
    struct State {
        unsigned started{}, active{}, ready{}, cancelled{}, finished{}, failMask{}, reject{}, polls{};
        bool slow{};
    };
    State* state{};
    unsigned flag{};
    Status index(State& runtime, auto regions, auto* files) {
        state = &runtime;
        for (unsigned i = 0; i < regions.size(); ++i) files[i].bytes = 64;
        return {};
    }
    Status begin(State& runtime, const char* path, const auto&, unsigned char* dest) {
        const auto id = path[0] == 'w' ? 0 : path[0] == 'e' ? 1 : 2;
        CHECK(!flag && &runtime == state && !(state->active & (1u << id)));
        if (state->reject & (1u << id)) return fail("Rejected");
        flag = 1u << id;
        state->active |= flag;
        ++state->started;
        std::memset(dest, id + 1, 64);
        return {};
    }
    Result<bool> poll(const auto&, unsigned char*, bool cancel) {
        CHECK(flag && (state->active & flag));
        ++state->polls;
        if (state->slow) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (cancel) state->cancelled |= flag;
        if (!(state->ready & flag)) return false;
        if (state->failMask & flag) return fail("Read failed");
        state->active &= ~flag;
        flag = 0;
        return true;
    }
    void finish() {
        CHECK(flag);
        state->active &= ~flag;
        ++state->finished;
        flag = 0;
    }
};

void simultaneousReads() {
    constexpr Vec3 seam{5,0,0}, north{0,0,20};
    using Stream = WorldStream<2, Controlled, 2>;
    static_assert(Stream::capacity == Stream::readLimit);
    Stream stream;
    Controlled::State jobs;
    Events ev;
    MUST(stream.open(jobs, map, ev.hooks(), 140, nullptr, {.transitionsPerFrame = 1}));
    MUST(stream.update(jobs, seam));
    CHECK(stream.activeReads() == 2 && stream.pending(0) && stream.pending(1));
    CHECK(stream.usage().used == 140 && stream.view(0).empty() && stream.view(1).empty());
    stream.each([](unsigned, auto) { CHECK(false); });
    jobs.ready = 2; // the second read finishes first
    MUST(stream.update(jobs, seam));
    CHECK(ev.mask == 2 && stream.pending(0) && !stream.pending(1));
    MUST(stream.update(jobs, north));
    CHECK(ev.mask == 0 && stream.usage().transitions == 1 && stream.usage().peak == 140);
    MUST(stream.update(jobs, north));
    CHECK(jobs.cancelled == 1 && stream.pending(2));
    jobs.ready = 7;
    MUST(settle(stream, jobs, seam)); // cancellation remains sticky on reversal
    CHECK(ev.mask == 3 && jobs.started == 5 && !jobs.active && stream.usage().cancelled == 2);
    stream.invalidate();
    CHECK(ev.mask == 0 && stream.usage().used == 12 && !stream.activeReads());
    jobs.failMask = 1;
    MUST(stream.update(jobs, seam));
    CHECK_ERROR(stream.update(jobs, seam));
    CHECK(jobs.finished == 1 && jobs.active == 2 && stream.pending(1));
    jobs.failMask = 0;
    MUST(settle(stream, jobs, seam));
    CHECK(ev.mask == 3 && !jobs.active);
    stream.invalidate();
    MUST(stream.update(jobs, seam));
    stream.close();
    CHECK(!jobs.active && jobs.finished == 3 && !stream.usage().used && ev.enters == ev.leaves);
    MUST(stream.open(jobs, map, ev.hooks(), 76));
    MUST(settle(stream, jobs, seam));
    CHECK(ev.mask == 1 && stream.usage().peak == 76);
    stream.close();
    jobs = {.reject=2};
    MUST(stream.open(jobs, map, {}, 140));
    MUST(stream.update(jobs, {}));
    WorldObserver fromEast[]{stream.predict({20,0,0}, {-16,0,0})};
    MUST(stream.updateObservers(jobs, fromEast));
    CHECK(jobs.active == 1 && stream.usage().pending && stream.usage().prefetchErrors == 1);
    jobs.ready = 1;
    MUST(stream.updateObservers(jobs, fromEast, false));
    CHECK(!jobs.active && !stream.usage().pending);
    stream.close();
    jobs = {.slow=true};
    MUST(stream.open(jobs, map, {}, 140, nullptr, {.microsecondsPerFrame=500}));
    MUST(stream.update(jobs, seam));
    MUST(stream.update(jobs, seam));
    CHECK(jobs.polls == 1 && !stream.usage().transitions);
}

void readSchedule() {
    WorldRegion grid[9]{};
    for (auto& cell : grid) cell = map[0];
    auto ticks = [&]<unsigned Reads>() {
        WorldStream<9, Delayed, Reads> stream;
        int runtime{};
        MUST(stream.open(runtime, grid, {}, 612, nullptr, {.transitionsPerFrame = 9}));
        for (unsigned n = 1; n <= 19; ++n) {
            MUST(stream.update(runtime, {}));
            if (stream.usage().pending) continue;
            CHECK(stream.usage().resident == 9 && stream.usage().peak == 612);
            return n;
        }
        return 0u;
    };
    CHECK(ticks.operator()<1>() == 19);
    CHECK(ticks.operator()<3>() == 7);
}

void preparationPriority() {
    Controlled::State jobs;
    Events ev;
    struct Stage {
        unsigned calls{}, slow{1}, cancelled{};
    } state;
    RegionPreparation stage{
        &state,
        [](void*, unsigned, std::span<const unsigned>) { return true; },
        [](void* p, unsigned id, bool cancel) -> Result<bool> {
            auto& s = *static_cast<Stage*>(p);
            ++s.calls;
            if (cancel) ++s.cancelled;
            return cancel || id != s.slow;
        },
        [](void*, unsigned) {}};
    WorldStream<2, Controlled, 2> stream;
    MUST(stream.open(jobs, map, ev.hooks(), 140, &stage));
    auto east = [&] { MUST(stream.update(jobs, {}, {16,0,0})); };
    east();
    jobs.ready = 2;
    east();
    CHECK(!state.calls && jobs.active == 3);
    jobs.ready = 3;
    east();
    CHECK(state.calls == 1 && ev.mask == 1 && jobs.active == 2);
    stream.invalidate();
    state.slow = 0;
    jobs.ready = 1;
    east();
    east();
    CHECK(!ev.mask && state.calls == 2 && jobs.active == 2);
    jobs.ready = 3;
    for (unsigned n = 0; n < 3 && !ev.mask; ++n)
        MUST(stream.update(jobs, {10,0,0}, {-16,0,0}));
    CHECK(ev.mask == 2 && state.cancelled == 1);
}

struct PairProbe {
    unsigned active{}, peak{}, reject{}, error{}, waiting{}, mask{}, loaded{};
    struct Loader {
        PairProbe* owner{};
        unsigned bit{};
        unsigned scratch(const WorldAsset&) const { return 8; }
        Status bind(PairProbe& p, const WorldAssetPlan&) { owner = &p; return {}; }
        Status bindShared(PairProbe& p, const WorldAssetPlan& plan, const Loader& first) {
            CHECK(&p == first.owner);
            return bind(p, plan);
        }
        Status begin(const WorldAsset& item) {
            const unsigned key = 1u << (item.path[0] - 'a');
            CHECK(!bit && !((owner->active | owner->mask) & key));
            if (owner->reject & key) return fail("Queue full");
            bit = key;
            owner->active |= bit;
            if (owner->peak < owner->active) owner->peak = owner->active;
            return {};
        }
        Result<bool> poll(const WorldAsset& item, bool cancel) {
            CHECK(bit == 1u << (item.path[0] - 'a'));
            if (bit & owner->error) return fail("Read error");
            if (bit & owner->waiting) return false;
            if (!cancel) {
                owner->mask |= bit;
                ++owner->loaded;
            }
            finish();
            return true;
        }
        void finish() { owner->active &= ~bit; bit = 0; }
        void close() { CHECK(!bit && !owner->active && !owner->mask); }
        Status release(const WorldAsset& item) {
            owner->mask &= ~(1u << (item.path[0] - 'a'));
            return {};
        }
    };
};

void pairedAssets() {
    constexpr WorldAsset files[]{{"a", WorldAssetKind::Model, 32}, {"b", WorldAssetKind::Texture, 16}};
    constexpr unsigned keys[]{0,1,1}, offsets[]{0,2,3,3};
    constexpr Vec3 seam{5,0,0}, far{80,0,0};
    auto check = [&](unsigned ram, unsigned operations, bool pair) {
        PairProbe p;
        WorldAssetPlan plan{files, keys, offsets, ram, 48, {operations}};
        WorldAssets<2, PairProbe::Loader, PairProbe::Loader> assets;
        WorldStream<2, Delayed, 2> stream;
        MUST(assets.open(p, plan, 3));
        MUST(stream.open(p, map, {}, 140, assets.stage()));
        for (unsigned n = 0; n < 20 && stream.usage().resident < 2; ++n) {
            MUST(stream.update(p, seam));
            CHECK(assets.usage().operations <= operations);
        }
        CHECK(stream.usage().resident == 2 && p.loaded == 2 && p.mask == 3 && p.peak == (pair ? 3u : 2u));
        CHECK(!assets.usage().staging && assets.usage().ram == 56 && assets.usage().peakRam == (pair ? 72u : 64u));
        CHECK(assets.usage().peakVram == 48);
        MUST(settle(stream, p, far));
        CHECK(!p.mask && assets.usage().ram == 8 && !assets.usage().vram);
        if (!pair) return;
        p.reject = 2;
        CHECK_ERROR(settle(stream, p, {}));
        CHECK(!p.active && !p.mask && !assets.usage().staging && assets.usage().ram == 8);
        p.reject = 0;
        p.error = 2;
        CHECK_ERROR(settle(stream, p, {}));
        CHECK(!p.active && !p.mask && !assets.usage().staging && assets.usage().ram == 8);
        p.error = 0;
        p.waiting = 2;
        for (unsigned n = 0; n < 6 && !p.active; ++n) MUST(stream.update(p, {}));
        CHECK(p.active == 3 && assets.usage().staging == 16 && assets.regionUsage(0).ram == 64);
        MUST(stream.update(p, far));
        CHECK(p.active == 2 && !p.mask && assets.usage().staging == 8);
        p.waiting = 0;
        MUST(settle(stream, p, {}));
        CHECK(p.mask == 3 && assets.usage().cancelled == 2 && assets.usage().ram == 56);
    };
    check(72, 2, true);
    check(64, 2, false);
    check(72, 1, false);
}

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

void forecastBudget() {
    int runtime{};
    Events events;
    WorldStream<3, Delayed> stream;
    WorldStreamPolicy policy{.maxDistance = 20, .prefetchSlots = 2, .prefetchBytes = 64};
    MUST(stream.open(runtime, map, events.hooks(), 224, nullptr, policy));
    MUST(settle(stream, runtime, {}));
    // East takes 0.25 s. North takes only 0.10 s, even though the entry
    // point is 80% along its clipped segment vs. 50% for east.
    WorldObserver cameras[]{stream.predict({}, {16, 0, 0}), stream.predict({}, {0, 0, 160})};
    CHECK(cameras[1].travel.z == 20 && cameras[1].horizonFraction == 0.25f);
    Delayed::ready = false;
    MUST(stream.updateObservers(runtime, cameras));
    CHECK(stream.usage().forecastRegions == 1 && stream.usage().forecastBytes == 64);
    CHECK(!stream.pending(2) && !stream.prepared(2) && stream.usage().pending);
    Delayed::ready = true;
    MUST(stream.updateObservers(runtime, cameras, false));
    CHECK(stream.pending(2) && !stream.pending(1));
    for (unsigned i = 0; i < 4; ++i) MUST(stream.updateObservers(runtime, cameras, false));
    CHECK(stream.prepared(2) && !stream.usage().pending && events.mask == 1);
    CHECK(stream.usage().forecastBytes == 64 && stream.usage().peak <= 160);
    cameras[1] = {{0, 0, 20}};
    MUST(stream.updateObservers(runtime, cameras));
    CHECK(events.mask == 5 && stream.usage().hits == 1 && stream.pending(1));
    CHECK(stream.usage().forecastBytes == 64 && stream.usage().peak <= 224);
    cameras[0].horizonFraction = 0;
    CHECK_ERROR(stream.updateObservers(runtime, cameras));
    cameras[0].horizonFraction = 1.1f;
    CHECK_ERROR(stream.updateObservers(runtime, cameras));
    stream.invalidate();
    CHECK(!stream.usage().forecastRegions && !stream.usage().forecastBytes);
    stream.close();

    // East ranks first but exceeds the forecast budget. The next region
    // lies beyond the sorted prefix and must still be considered.
    WorldStream<2, Uneven> varied;
    MUST(varied.open(runtime, map, {}, 224, nullptr, policy));
    MUST(settle(varied, runtime, {}));
    cameras[0] = varied.predict({}, {32, 0, 0});
    cameras[1] = varied.predict({}, {0, 0, 40});
    MUST(varied.updateObservers(runtime, cameras));
    CHECK(varied.pending(2) && varied.usage().forecastBytes == 64);
    MUST(settle(varied, runtime, {10, 0, 0}));
    CHECK(varied.view(1).size() == 96 && !varied.usage().forecastBytes);
    varied.close();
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
    simultaneousReads();
    readSchedule();
    preparationPriority();
    pairedAssets();
    demand();
    singleSlotPriority();
    idleRetention();
    regionHandoff();
    regionDetails();
    budgets();
    simulated();
    prediction();
    forecastPriority();
    forecastBudget();
    predictedAssets();
    deadline();
    const auto root = std::filesystem::absolute("world-test-assets");
    std::filesystem::create_directories(root);
    for (unsigned i = 0; i < 3; ++i)
        std::ofstream(root/map[i].path, std::ios::binary) << std::string(64,char(i+1));
    Config config{.workers = 2, .headless = true};
    config.assetRoot = root;
    auto runtime = MUST(Runtime::create(config));
    {
        Events check;
        WorldStream<2, detail::WorldReader, 2> both;
        MUST(both.open(runtime, map, check.hooks(), 140));
        MUST(both.update(runtime, {5,0,0}));
        CHECK(both.activeReads() == 2);
        MUST(settle(both, runtime, {5,0,0}));
        CHECK(check.mask == 3 && both.usage().loaded == 2);
    }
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
