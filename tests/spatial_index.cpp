#include "Check.hpp"
#include <Alpha/Engine/AdvancedPhysics.hpp>
#include <Alpha/Engine/CharacterController3D.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>
#include <Alpha/Engine/SceneSpatial.hpp>
#include <limits>
#include <array>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
constexpr SpatialBounds all{{-10000, -10000, -10000}, {10000, 10000, 10000}};
void sceneVisibility() {
    struct Body {
        Vec3 position;
        bool enabled{true};
        bool active() const { return enabled; }
        SpatialBounds box() const { return SpatialBounds::around(position, {.5f,.5f,.5f}); }
    };
    struct Level {
        Body bodies[5]{{{0,0,-4}}, {{5.25f,0,-5}}, {{0,0,-5}, false}, {{0,0,3}}, {{0,0,-15}}};
        unsigned version{};
        unsigned objectCount() const { return 5; }
        unsigned revision() const { return version; }
        const Body* object(int&, unsigned i) const { return &bodies[i]; }
    } level;
    int runtime{};
    SpatialStorage<5> storage;
    SceneSpatial objects(level, runtime, SpatialIndex(storage));
    auto build = [&] {
        return objects.rebuild([](unsigned i, const Body& body) { return SceneProxy{body.box(), 1u<<i, i == 1}; });
    };
    CHECK(build());
    unsigned found{};
    auto collect = [&](unsigned i, const auto&) { found |= 1u<<i; };
    CameraFrustum visible({}, {90}, 1, 10);
    CHECK(objects.eachIf(all, visible, collect) && found == 3);
    found = 0;
    level.bodies[1].position = {18,2,-3};
    CHECK(objects.refresh(1, level.bodies[1].box(), 2));
    CHECK(objects.eachIf(all, visible, collect) && found == 1);
    found = 0;
    Transform rotated{};
    rotated.rotation.y = 180;
    CHECK(objects.eachIf(all, CameraFrustum(rotated,{60},1,10),collect) && found == 8);
    found = 0;
    CHECK(objects.each(all, collect, 6) && found == 2);
    CHECK(!objects.each(all, [&](unsigned, const auto&) { ++level.version; }));
    CHECK(level.version == 1 && !objects.current() && !objects.each(all, collect));
    CHECK(build());
    CHECK(!objects.refresh(0, level.bodies[0].box(), 1) && !objects.current());
    CHECK(build());
    SpatialIndex(storage).clear();
    CHECK(!objects.current());
}

struct Selected {};
struct TrackedBody {
    Vec3 position{};
    unsigned layer{1};
    bool enabled{true}, moving{}, selected{true};
    Selected marker{};
    bool active() const { return enabled; }
    template <class T> const T* getComponent() const { return selected ? &marker : nullptr; }
    SceneProxy proxy() const { return {SpatialBounds::around(position, {.25f, .25f, .25f}), layer, moving}; }
};
struct WorldStamp {
    unsigned membership{};
    bool valid{true};
    WorldStamp membershipRevision() const { return *this; }
    explicit operator bool() const { return valid; }
    unsigned operator*() const { return membership; }
};
template <unsigned N> struct TrackedLevel {
    TrackedBody items[N];
    unsigned size{N}, revision_{};
    mutable unsigned reads{};
    unsigned objectCount() const { return size; }
    unsigned revision() const { return revision_; }
    const TrackedBody* object(WorldStamp&, unsigned i) const {
        CHECK(i < size);
        ++reads;
        return &items[i];
    }
};
auto describe = [](unsigned, const TrackedBody& b) { return b.proxy(); };

void trackedScene() {
    constexpr unsigned N = 97;
    TrackedLevel<N> level;
    WorldStamp runtime;
    SpatialStorage<N> storage;
    SpatialIndex live(storage);
    auto track = SceneSpatial(level, runtime, live).track<Selected>(describe, 1);
    for (unsigned i = 0; i < N; ++i) {
        auto& b = level.items[i];
        b.position = {float(i % 11), 0, float(i / 11)};
        b.moving = i % 3 == 0;
        b.layer = 1u << (i % 3);
    }
    const SpatialBounds local{{1, -1, 1}, {4, 1, 3}};
    auto verify = [&](SpatialBounds bounds, unsigned mask = ~0u) {
        bool seen[N]{};
        auto accept = [](SpatialBounds b) { return b.max.z >= 0; };
        CHECK(track.eachIf(
            bounds, accept,
            [&](unsigned i, const TrackedBody& b) {
                CHECK(i < level.size && !seen[i] && &b == level.items + i);
                seen[i] = true;
            },
            mask));
        for (unsigned i = 0; i < level.size; ++i) {
            const auto& b = level.items[i];
            const auto box = b.proxy().bounds;
            CHECK(seen[i] ==
                  bool(b.selected && b.enabled && (b.layer & mask) && box.intersects(bounds) && accept(box)));
        }
    };
    unsigned epoch = 1;
    auto tick = [&](unsigned budget) {
        level.reads = 0;
        auto p = track.advance(budget, epoch);
        CHECK(!p.failed && p.work <= budget && level.reads <= p.work && p.current() == track.current());
        return p;
    };
    auto finish = [&] {
        for (unsigned i = 0; i <= 5 * N && !track.current(); ++i) {
            tick(1);
            verify(local, i % 8);
        }
        CHECK(track.current());
        CHECK(tick(1).work == 0);
    };
    verify(local);
    CHECK(!tick(0).ready);
    for (unsigned i = 0; i < 21; ++i) {
        auto p = tick(7);
        CHECK(storage.view().empty());
        level.reads = 0;
        verify({{900, 0, 0}, {999, 1, 1}});
        CHECK(level.reads == N - p.checked);
        verify(all);
    }
    // A revision changes while the heap is still being built.
    ++level.revision_;
    level.size = N - 2;
    verify(all);
    finish();
    CHECK(storage.view().size() == level.size);

    // Exercise both a static refit and a grid move without rebuilding.
    const auto generation = live.generation();
    level.items[1].position = {3, 0, 3};
    level.items[90].position = {1, 0, 1};
    ++epoch;
    for (unsigned i = 0; i < 12; ++i) {
        tick(4);
        verify(local);
    }
    finish();
    CHECK(live.generation() == generation);
    level.items[1].position = {-300, 0, -2};
    CHECK(track.refresh(1));
    verify(local);
    level.items[2].selected = false;
    ++runtime.membership;
    CHECK(!track.current());
    verify(all);
    tick(2);
    finish();
    level.items[2].selected = true;
    ++runtime.membership;
    tick(2);
    finish();
    verify(all);

    // Unversioned transform writes rotate through the verification budget.
    // A query always includes matching objects outside the verified interval.
    for (unsigned frame = 0; frame < 157; ++frame) {
        auto& b = level.items[(frame * 43) % level.size];
        b.position = {float(frame % 7), 0, float(frame % 9)};
        b.layer = 1u << (frame % 3);
        b.enabled = frame % 13 != 0;
        if (frame == 19) b.moving = !b.moving;
        level.reads = 0;
        auto p = track.advance(11);
        CHECK(p.work <= 11 && level.reads <= p.work && !p.failed);
        verify(local, frame % 8);
    }
    ++epoch;
    tick(7);
    finish();
    CHECK(!track.each(all, [&](unsigned, const auto&) { ++runtime.membership; }));
    live.clear();
    verify(all);
    finish();
    runtime.valid = false;
    CHECK(track.advance(3).failed && !track.each(all, [](unsigned, const auto&) {}));
    runtime.valid = true;
    level.size = 0;
    CHECK(tick(0).current() && storage.view().empty());
    level.size = N;
    verify(all);
    finish();

    // Moving between collection and publication invalidates even the
    // captured slot. A query must not report its stale bounds.
    ++level.revision_;
    CHECK(tick(14).checked == 14);
    level.items[3].position = {902, 0, 0};
    level.items[3].enabled = true;
    ++epoch;
    CHECK(tick(1).checked == 0);
    verify({{900, -1, -1}, {999, 1, 1}});
    finish();
    verify({{900, -1, -1}, {999, 1, 1}});

    SpatialStorage<2> small;
    auto fallback = SceneSpatial(level, runtime, SpatialIndex(small)).track(describe);
    CHECK(fallback.advance(3).failed);
    unsigned n{};
    CHECK(fallback.each(all, [&](unsigned, const auto&) { ++n; }) && n > 2);
}

#if !ALPHA_PS1
void stagedStress() {
    constexpr unsigned N = 4096;
    TrackedLevel<N> level;
    WorldStamp runtime;
    DynamicSpatialStorage storage;
    CHECK(storage.resize(N));
    auto track = SceneSpatial(level, runtime, SpatialIndex(storage)).track(describe, 2);
    for (unsigned i = 0; i < N; ++i)
        level.items[i].position = {float((i * 3083) % N), 0, 0};
    unsigned work = 0;
    do {
        level.reads = 0;
        auto p = track.advance(13, 0);
        work += p.work;
        CHECK(p.work <= 13 && level.reads <= p.work && !p.failed && work <= 4 * N);
    } while (!track.current());
    CHECK(work >= N);
    unsigned count{}, visited{};
    const SpatialBounds area{{25, -1, -1}, {33, 1, 1}};
    CHECK(track.eachIf(
        area,
        [&](SpatialBounds) {
            ++visited;
            return true;
        },
        [&](unsigned, const auto&) { ++count; }));
    CHECK(count == 9 && visited < 64);
    // All moving bodies in a single bucket with no search for the previous
    // link on update, including transitions to/from the oversized list.
    for (auto& b : level.items) {
        b.position = {};
        b.moving = true;
    }
    ++level.revision_;
    for (unsigned j = 0; j < 2 * N; j += 16)
        CHECK(track.advance(16, 1).work == 16);
    CHECK(track.current());
    for (unsigned i = 0; i < N; i += 2) {
        level.items[i].position.x = i % 4 ? 10.f : 1.e19f;
        CHECK(track.refresh(i));
    }
    count = 0;
    CHECK(track.each({{-1, -1, -1}, {1, 1, 1}}, [&](unsigned, const auto&) { ++count; }));
    CHECK(count == N / 2);
    CHECK(storage.resize(1));
    CHECK(!track.current() && track.advance(1).failed);
}
#endif

unsigned seed = 1204;
unsigned randomBits() {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}
float sample(float radius) {
    return (int(randomBits() % 20001) - 10000) * radius * .0001f;
}
Vec3 position(float r) {
    return {sample(r), sample(r), sample(r)};
}
unsigned hits(SpatialView view, SpatialBounds area = all, unsigned mask = ~0u) {
    unsigned count = 0;
    view.query(area, [&](unsigned) { ++count; }, mask);
    return count;
}

void broadphase() {
    constexpr unsigned count = 353;
    SpatialStorage<count> storage;
    SpatialIndex index(storage);
    SpatialItem items[count];
    for (unsigned i = 0; i < count; ++i)
        items[i] = {SpatialBounds::around(position(20), {.4f, 1, .7f}), i * 53, 1u << (i % 4), i % 3 != 0};
    // Deliberately include a huge object, cell boundaries and hash collisions.
    items[1].bounds = all;
    items[2].bounds = {{-2, -2, -2}, {0, 0, 0}};
    CHECK(index.build(items, 2.f));
    CHECK(index.size() == count);
    for (unsigned trial = 0; trial < 1100; ++trial) {
        unsigned slot = randomBits() % count;
        auto& item = items[slot];
        auto box = SpatialBounds::around(position(16), {1, 1, 1});
        if (item.dynamic) {
            item.layer = 1u << (trial % 4);
            item.bounds = box;
            CHECK(index.update(item.index, box, item.layer));
        } else
            CHECK(!index.update(item.index, box));
        auto mask = randomBits() & 15;
        if (trial % 3 == 0) box = all;
        bool seen[count]{};
        CHECK(!index.query(
            box,
            [&](unsigned id) {
                const auto i = id / 53;
                CHECK(i < count && id == items[i].index && !seen[i]);
                seen[i] = true;
            },
            mask));
        for (unsigned i = 0; i < count; ++i)
            CHECK(seen[i] == bool((items[i].layer & mask) && box.intersects(items[i].bounds)));
    }
    unsigned n = 0;
    CHECK(storage.view().query(all, [&](unsigned) {
        ++n;
        return true;
    }));
    CHECK(n == 1);
    n = 0;
    CHECK(!index.query(all, [&](unsigned) { return ++n; }));
    CHECK(n == count);
    CHECK(!index.update(999999u, all));
    CHECK(!index.update(items[1].index, {{1, 1, 1}, {}}));
    CHECK(!index.build(count + 1, [](unsigned) { return SpatialItem{}; }));
    CHECK(index.empty());
    CHECK(!index.build(items, 0));
    items[5].index = items[4].index;
    CHECK(!index.build(items) && index.empty());
    CHECK(index.build(1, [](unsigned) { return SpatialItem{all, 1, 1, true}; }, .0001f));
    CHECK(hits(storage.view(), {{-1e20f, -1e20f, -1e20f}, {1e20f, 1e20f, 1e20f}}) == 1);
    CHECK(!index.build(1, [](unsigned) { return SpatialItem{{{0, 0, 0}, {-1, 0, 1}}}; }));
}

void rays() {
    SpatialBounds box{{4, -1, -1}, {5, 1, 1}};
    CHECK(SpatialRay({}, {1, 0, 0}, std::numeric_limits<float>::infinity())(box));
    CHECK(!SpatialRay({}, {-1, 0, 0}, 100)(box));
    CHECK(!SpatialRay({6, 2, 0}, {-2, 0, 0}, 1)(box));
    CHECK(SpatialRay({6, 2, 0}, {-2, 0, 0}, 1, {0, 1, 0})(box));
    CHECK(!SpatialRay({0, 0, 0}, {3, 0, 0}, 1)(box));
    CHECK(SpatialRay({4, 1, 0}, {}, 0)(box));
    CHECK(!SpatialRay({4, 1, 0}, {}, -1)(box));
}

#if !ALPHA_PS1
void travellingBodies() {
    using constraints::SweepCandidates;
    SweepCandidates shots;
    auto projectile = [](unsigned i) { return Collider3D::sphere({0, float(i * 7), 10}, .4f); };
    const auto obstacle = Collider3D::box({3, 2, -8}, {.4f, .5f, .5f});
    for (unsigned count : {3u, 48u, 3u}) {
        shots.clear();
        for (unsigned i = 0; i < count; ++i)
            shots.addShot(i);
        shots.build<2>([&](unsigned i) { return SweepCandidates::travelled<2>(projectile(i), {6, 0, 0}); });
        // The two objects only cross during the step, with different z layers in a 2D scene.
        auto found = shots.query<2>(obstacle, {0, -4, 0});
        CHECK(found.size() == (count == 3 ? 3 : 1) && found[0] == 0);
        if (count > 3) {
            CHECK(shots.query<2>(obstacle, {}).empty());
            CHECK(shots.query<2>(obstacle, {0, 7, 0}).front() == 1);
        }
    }
}

void storageLife() {
    DynamicSpatialStorage owner;
    CHECK(owner.view().empty());
    SpatialIndex index(owner);
    CHECK(owner.resize(33));
    auto item = [](unsigned i) { return SpatialItem{all, 70 - i, i % 2 + 1, i % 2 != 0}; };
    CHECK(index.build(33, item));
    DynamicSpatialStorage copy = owner, assigned;
    SpatialIndex before(assigned);
    assigned = copy;
    CHECK(hits(before.view()) == 33);
    DynamicSpatialStorage moved = std::move(owner);
    CHECK(owner.view().empty() && hits(index.view()) == 33);
    CHECK(index.update(69, {{20000, 0, 0}, {20000, 0, 0}}));
    CHECK(hits(moved.view()) == 32 && hits(copy.view()) == 33 && hits(assigned.view()) == 33);
    CHECK(moved.resize(3) && index.empty() && index.build(3, item));
    CHECK(hits(index.view()) == 3);
    CHECK(copy.resizeStatic(80));
    SpatialIndex fixed(copy);
    CHECK(!fixed.build(33, item));
    CHECK(fixed.build(80, [](unsigned i) { return SpatialItem{all, 100 - i}; }));
    CHECK(hits(copy.view()) == 80 && !fixed.update(100, all));
    CHECK(!fixed.build(10, [](unsigned) { return SpatialItem{all, 1}; }));
    CHECK(!fixed.build(81, item) && fixed.empty());
    assigned = owner;
    CHECK(before.empty() && !before.build(1, item));
    CHECK(assigned.resize(0) && before.empty());
    CHECK(hits(moved.view()) == 3);
}
#endif

template <unsigned D> void compareQueries() {
    using P = QueryPoint<D>;
    using Shape = Collider<D>;
    using Hit = QueryHit<D>;
    constexpr unsigned count = 181;
    Shape shapes[count];
    for (unsigned i = 0; i < count; ++i) {
        auto center = query::point<D>(position(15));
        auto id = i + 100;
        shapes[i] = i % 3 == 0   ? Shape::box(center, query::point<D>({.5f, .7f, .9f}), id)
                    : i % 3 == 1 ? Shape::capsule(center, .3f, 2, id)
                                 : Shape::sphere(center, .6f, id);
        shapes[i].rotation = D == 2 ? Vec3{0, 0, sample(180)} : position(180);
        shapes[i].layer = 1u << (i % 3);
    }
    SpatialStorage<count> storage;
    SpatialIndex index(storage);
    auto moving = [](unsigned i) { return i % 2 != 0; };
    const PhysicsQueries<D> reference(shapes);
    static_assert(sizeof(reference) == sizeof(std::span<const Shape>));
    PhysicsQueries<D, true> scene(shapes, index, moving, 2);
    CHECK(scene.indexed());
    for (unsigned pass = 0; pass < 700; ++pass) {
        auto i = 1 + 2 * (randomBits() % (count / 2));
        shapes[i].center = query::point<D>(position(14));
        shapes[i].layer = 1u << (pass % 3);
        CHECK(scene.refresh(i));
        const P start = query::point<D>(position(11)), delta = query::point<D>(position(22));
        QueryFilter filter{randomBits() & 7, i + 100};
        auto same = [](Hit a, Hit b) {
            CHECK(a.index == b.index && a.id == b.id && a.distance == b.distance && a.penetration == b.penetration);
        };
        same(scene.raycast(start, delta, filter), reference.raycast(start, delta, filter));
        same(scene.sphereCast(start, delta, .7f, filter), reference.sphereCast(start, delta, .7f, filter));
        same(scene.capsuleCast(start, delta, .55f, 2.5f, filter),
             reference.capsuleCast(start, delta, .55f, 2.5f, filter));
        Hit a[5], b[5];
        auto n = reference.overlap(start, 4, b, filter);
        CHECK(scene.overlap(start, 4, a, filter) == n);
        for (unsigned j = 0; j < std::min(n, 5u); ++j)
            same(a[j], b[j]);
    }
    // Equal distances and limited output are ordered by original slot, even
    // if the dynamic entries were inserted in the opposite order.
    for (unsigned i = 0; i < count; ++i)
        shapes[i] = Shape::sphere({}, 1, i);
    CHECK(scene.rebuild(moving));
    CHECK(scene.raycast({}, {}).index == 0);
    Hit out[2];
    CHECK(scene.overlap({}, 2, out) == count && out[0].index == 0 && out[1].index == 1);
    CHECK(!scene.refresh(0) && !scene.indexed());
    CHECK(scene.overlap({}, 2) == count);
    CHECK(scene.rebuild(moving));
    CHECK(index.build(count, [](unsigned i) { return SpatialItem{all, i + 999}; }));
    CHECK(!scene.indexed() && scene.overlap({}, 2) == count);
    CHECK(!scene.refresh(1) && index.size() == count);
    SpatialStorage<1> tiny;
    PhysicsQueries<D, true> fallback(shapes, SpatialIndex(tiny), moving);
    CHECK(!fallback.indexed() && fallback.overlap({}, 2) == count);
}

void character() {
    SpatialStorage<2> storage;
    Collider3D shapes[]{Collider3D::box({0, -.5f, 0}, {50, .5f, 50}, 1), Collider3D::box({2, 1, 0}, {.5f, 1, 1}, 2)};
    IndexedQueries3D world(shapes, SpatialIndex(storage), [](unsigned i) { return i == 1; });
    const CharacterController3D player;
    CHECK(player.move(world, {0, .9f, 0}, {4, 0, 0}).hitWall);
    IndexedNavObstacles obstacles{world, .2f, 1.8f, {.ignore = 1}};
    CHECK(!obstacles({0, 0, 0}, {4, 0, 0}));
    shapes[1].center.z = 10;
    CHECK(world.refresh(1));
    CHECK(!player.move(world, {0, .9f, 0}, {4, 0, 0}).hitWall);
    CHECK(obstacles({0, 0, 0}, {4, 0, 0}));
}
} // namespace
int main() {
    trackedScene();
#if !ALPHA_PS1
    stagedStress();
#endif
    sceneVisibility();
    broadphase();
    rays();
#if !ALPHA_PS1
    storageLife();
    travellingBodies();
#endif
    compareQueries<2>();
    compareQueries<3>();
    character();
    return 0;
}
