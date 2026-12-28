#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/RegionAssets.hpp>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;

namespace {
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
    Status index(auto&, auto regions, auto* records) {
        for (unsigned i = 0; i < regions.size(); ++i) records[i].bytes = 64;
        return {};
    }
    Status begin(auto&, const char* file, const auto&, unsigned char* dest) {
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
    simulated();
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
    RegionAssets owner(runtime, keys, events.hooks());
    auto cache = runtime.resources();
    const auto shared = MUST(cache.emplace<unsigned>("shared.mat", 9u));
    const auto unique = MUST(cache.emplace<unsigned>("west.mat", 8u));
    const auto global = MUST(cache.emplace<unsigned>("permanent", 7u));
    WorldStream<2> stream;
    MUST(stream.open(runtime, map, owner.hooks(), 160));
    MUST(settle(stream, runtime, {5,0,0}));
    CHECK(events.mask == 3);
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
