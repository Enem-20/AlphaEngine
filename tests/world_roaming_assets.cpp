#include "Check.hpp"
#include <Alpha/Engine/WorldAssets.hpp>
using namespace Alpha::Engine;

namespace {
constexpr WorldAsset files[]{
    {"a.mesh", WorldAssetKind::Model, 32},
    {"b.png", WorldAssetKind::Texture, 16},
    {"c.png", WorldAssetKind::Texture, 8},
    {"d.mesh", WorldAssetKind::Model, 32},
    {"e.mesh", WorldAssetKind::Model, 24},
    {"f.mesh", WorldAssetKind::Detail, 16},
};
constexpr unsigned keys[]{0,1,2,3,5,4}, offsets[]{0,5,6};
constexpr WorldMaterialAsset aliases[]{{"car.mat", 1}, {"car.mat", 2}};
constexpr WorldAssetPlan plan{files, keys, offsets, 96, 96, {1}, aliases};

struct Cache {
    unsigned live{}, reading{};
    bool reject{}, delayCancel{};
    void* context{};
    bool (*detail)(void*, const char*){};
};
struct Loader {
    Cache* cache;
    Status bind(Cache& r, const WorldAssetPlan&) { cache = &r; return {}; }
    Status attach(void* context, bool (*request)(void*, const char*)) {
        cache->context = context;
        cache->detail = request;
        return {};
    }
    void detach() { cache->detail = nullptr; }
    static unsigned bit(const WorldAsset& file) { return 1u << (file.path[0] - 'a'); }
    Status begin(const WorldAsset& file) {
        CHECK(!cache->reading && !(cache->live & bit(file)));
        cache->reading = bit(file);
        return {};
    }
    Result<bool> poll(const WorldAsset& file, bool cancel) {
        CHECK(cache->reading == bit(file));
        if (cancel && std::exchange(cache->delayCancel, false)) return false;
        if (cache->reject) return fail("decoder");
        if (!cancel) cache->live |= cache->reading;
        cache->reading = 0;
        return true;
    }
    void finish() { cache->reading = 0; }
    Status release(const WorldAsset& file) { cache->live &= ~bit(file); return {}; }
    void close() { CHECK(!cache->reading && !cache->live); }
};
struct Member {
    MeshRenderer mesh;
    Material paint;
    MeshLod lod;
    template<class T> const T* getComponent() const {
        if constexpr (std::is_same_v<T, MeshRenderer>) return &mesh;
        if constexpr (std::is_same_v<T, Material>) return &paint;
        if constexpr (std::is_same_v<T, MeshLod>) return &lod;
        return nullptr;
    }
};
}

int main() {
    Cache cache;
    WorldAssets<2, Loader> assets;
    auto invalid = plan;
    constexpr WorldMaterialAsset bad[]{{"car.mat", 0}};
    invalid.materials = bad;
    CHECK_ERROR(assets.open(cache, invalid, 2));
    MUST(assets.open(cache, plan, 2));
    auto& stage = *assets.stage();
    auto load = [&](unsigned region) {
        for (unsigned step = 0; step < 16; ++step)
            if (MUST(stage.prepare(stage.context, region, false))) return;
        CHECK(false);
    };
    load(0);
    CHECK(cache.live == 15 && assets.usage().ram == 88);
    Member car, wheel;
    car.mesh.model.path = "a.mesh";
    car.paint.source = "car.mat";
    wheel.paint.texture = "b.png"; // Also used by the car material.
    wheel.lod.medium.path = "f.mesh";
    auto tree = [&](auto visit) { visit(car); visit(wheel); };
    MUST(assets.sync(10, 1, tree));
    MUST(assets.sync(11, 1, tree));
    CHECK(assets.changed());
    MUST(assets.sync(10, 1, tree));
    CHECK(!assets.changed());
    stage.rollback(stage.context, 0);
    CHECK(cache.live == 7 && assets.usage().ram == 56);
    CHECK(cache.detail && !cache.detail(cache.context, "f.mesh") && assets.usage().waiting == 1);
    stage.tick(stage.context, true);
    stage.tick(stage.context, true);
    load(1);
    CHECK(cache.live == 23 && assets.regionUsage(1).ram == 80 && assets.usage().loads == 5);
    assets.drop(10);
    CHECK(cache.live == 23);
    assets.drop(11);
    CHECK(cache.live == 16 && !cache.detail(cache.context, "f.mesh") && !assets.usage().waiting);

    CHECK(!MUST(assets.wake(11, 1, tree)));
    MUST(assets.advance(false));
    CHECK(cache.reading && !MUST(stage.prepare(stage.context, 0, false)));
    cache.delayCancel = true;
    assets.drop(11);
    MUST(assets.advance(true));
    CHECK(cache.reading);
    CHECK(!MUST(assets.wake(11, 1, tree)));
    MUST(assets.advance(false)); // A renewed interest cannot undo an in-flight cancellation.
    CHECK(!cache.reading && cache.live == 16 && assets.usage().cancelled == 1);
    CHECK(!MUST(assets.wake(11, 1, tree)));
    MUST(assets.advance(false));
    cache.reject = true;
    CHECK_ERROR(assets.advance(false));
    CHECK(assets.usage().failures == 1 && !cache.reading && assets.pending(11));
    cache.reject = false;
    for (unsigned i = 0; i < 6; ++i) {
        MUST(assets.advance(false));
        CHECK(assets.usage().operations <= 1);
    }
    CHECK(MUST(assets.wake(11, 1, tree)) && !assets.waiting() && cache.live == 23);
    car.paint.source = "persistent.mat";
    MUST(assets.sync(11, 1, tree));
    CHECK(cache.live == 19); // Wheel still owns b.png.
    wheel.mesh.model.path = "d.mesh";
    car.paint.source = "car.mat";
    CHECK_ERROR(assets.sync(11, 1, tree)); // Keep the old set on budget failure.
    CHECK(cache.live == 19 && assets.usage().peakRam <= plan.ramBudget);
    assets.resetTravellers();
    CHECK(cache.live == 16);
    car.paint.source = {};
    wheel.mesh.model.path = {};
    Member detail;
    detail.lod.medium.path = "f.mesh";
    MUST(assets.sync(12, 1, [&](auto visit) { visit(detail); }));
    CHECK(!cache.detail(cache.context, "f.mesh"));
    stage.tick(stage.context, false);
    CHECK(cache.reading == 32);
    CHECK(!MUST(assets.wake(11, 1, tree)));
    stage.tick(stage.context, false);
    MUST(assets.advance(false)); // Draining the detail transfer spent this frame's one operation.
    CHECK(!cache.reading && assets.pending(11));
    stage.tick(stage.context, false);
    MUST(assets.advance(false));
    CHECK(cache.reading == 1);
    assets.close();
}
