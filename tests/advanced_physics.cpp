#include "Check.hpp"
#include <Alpha/Engine/AdvancedPhysics.hpp>
#include <vector>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
bool closeEnough(float a, float b) {
    return std::abs(a - b) < .0002f;
}

void triangle() {
    constexpr ModelVertex vertices[]{{-2, -2, 0}, {2, -2, 0}, {0, 2, 0}};
    constexpr std::uint32_t indices[]{0, 1, 2}, bad[]{0, 1, 3};
    CollisionGeometry geometry({vertices, indices});
    CHECK(geometry.valid());
    CHECK(!CollisionGeometry({vertices, bad}).valid());
    auto ball = Collider3D::sphere({0, 0, 5}, .2f);
    Vec3 motion{0, 0, -10};
    auto hit = geometry.cast(ball, motion, MeshCollider3D{});
    CHECK(hit && closeEnough(hit.fraction, .48f) && hit.normal.z > .999f && hit.triangle == 0);
    CHECK(geometry.cast(ball, motion, MeshCollider3D{.twoSided = false}));
    ball.center.z = -5;
    CHECK(!geometry.cast(ball, {0, 0, 10}, MeshCollider3D{.twoSided = false}));
    CHECK(geometry.cast(ball, {0, 0, 10}, MeshCollider3D{}));
    ball.center = {-1.6f, 1.8f, 5}; // Inside the AABB, outside the triangle.
    CHECK(!geometry.cast(ball, motion, MeshCollider3D{}));
    // Glancing sweeps have to hit the rounded edge or tip, not the plane.
    ball.center = {0, -2.12f, 5};
    auto edge = geometry.cast(ball, motion, MeshCollider3D{});
    CHECK(edge && closeEnough(edge.fraction, .484f) && closeEnough(edge.normal.y, -.6f));
    ball.center = {0, 2.12f, 5};
    auto tip = geometry.cast(ball, motion, MeshCollider3D{});
    CHECK(tip && closeEnough(tip.fraction, .484f) && closeEnough(tip.normal.y, .6f));
    ball.center = {0, 0, .1f};
    auto overlap = geometry.cast(ball, {}, MeshCollider3D{});
    CHECK(overlap && overlap.fraction == 0 && closeEnough(overlap.penetration, .1f));
    ball.center = {0, 0, .2f};
    CHECK(!geometry.cast(ball, {0, 0, 1}, MeshCollider3D{}));
    ball.center = {2, -1, 100};
    CollisionGeometry mirrored({vertices, indices}, {{}, {}, {-2, 1, 0}});
    auto fast = mirrored.cast(ball, {0, 0, -2000}, MeshCollider3D{});
    CHECK(fast && closeEnough(fast.fraction, .0499f) && fast.normal.z > .999f);
    auto box = Collider3D::box({0, 0, 5}, {.2f, .2f, .5f});
    CHECK(closeEnough(geometry.cast(box, motion, MeshCollider3D{}).fraction, .45f));
    auto capsule = Collider3D::capsule({0, 0, 5}, .2f, 1);
    CHECK(closeEnough(geometry.cast(capsule, motion, MeshCollider3D{}).fraction, .48f));
    CollisionGeometry turned({vertices, indices}, {{1, 0, 0}, {0, 90, 0}, {1, 2, 1}});
    ball.center = {5, 0, 0};
    auto side = turned.cast(ball, {-10, 0, 0}, MeshCollider3D{});
    CHECK(closeEnough(side.fraction, .38f) && side.normal.x > .999f);
}

void indexedSurfaces() {
    std::vector<ModelVertex> points;
    std::vector<std::uint32_t> faces;
    constexpr unsigned width = 16;
    for (unsigned row = 0; row <= width; ++row)
        for (unsigned col = 0; col <= width; ++col)
            points.push_back({float(col) - 8, .1f * ((row * 3 + col) % 7), float(row) - 8});
    for (unsigned row = 0; row < width; ++row)
        for (unsigned col = 0; col < width; ++col) {
            // A painted layer can omit cells and even whole rows.
            if (row == 3 || col % 7 == row % 5) continue;
            const auto a = (width + 1) * row + col, c = a + width + 1;
            faces.insert(faces.end(), {a, c, a + 1, a + 1, c, c + 1});
        }
    Model source{points, faces};
    auto lease = [&](unsigned version) {
        return MUST(Asset<Model>::take({Model::assetType, sizeof(Model), alignof(Model), &source, version}));
    };
    CollisionIndex index;
    auto compare = [&](unsigned version, bool grid) {
        auto asset = lease(version);
        for (Transform pose : {Transform{}, Transform{{1, 2, 3}, {5, -30, 15}, {-2, .5f, 1}},
                               Transform{{-2, -1, 0}, {}, {1, 0, 2}}}) {
            const CollisionGeometry reference(source, pose);
            const CollisionGeometry accelerated(asset, pose, index);
            CHECK(accelerated.valid() && index.heightField() == grid && index.hierarchy() != grid);
            SpatialBounds area;
            CHECK(accelerated.sweptBounds({0, 0, 1}, area));
            unsigned hits{};
            for (unsigned i = 0; i < 300; ++i) {
                Vec3 from{float(i % 21) - 10, 10, float(i * 17 % 19) - 9};
                Vec3 delta{i % 4 == 1 ? 5.f : 0.f, -20, i % 7 == 0 ? -4.f : 0.f};
                auto body = i % 3 == 0 ? Collider3D::box(from, {.3f, .4f, .5f})
                          : i % 3 == 1 ? Collider3D::capsule(from, .2f, 1) : Collider3D::sphere(from, .25f);
                body.rotation = {10, 20, 30};
                const MeshCollider3D surface{.twoSided = i % 5 != 0};
                const auto a = reference.cast(body, delta, surface);
                const auto b = accelerated.cast(body, delta, surface);
                CHECK(a.triangle == b.triangle && a.fraction == b.fraction && a.penetration == b.penetration);
                CHECK(a.normal.x == b.normal.x && a.normal.y == b.normal.y && a.normal.z == b.normal.z);
                hits += bool(b);
            }
            CHECK(hits);
        }
    };
    compare(1, true);
    for (auto& v : points) v.y = 0;
    {
        auto asset = lease(2);
        CollisionGeometry ground(asset, {}, index);
        const auto sphere = Collider3D::sphere({.5f, 1, 0}, .25f);
        const auto onEdge = ground.cast(sphere, {0, -2, 0}, MeshCollider3D{});
        CHECK(onEdge && onEdge.normal.y == 1 && onEdge.fraction == .375f);
        CHECK(!ground.cast(sphere, {0, 2, 0}, MeshCollider3D{}));
        auto under = sphere;
        under.center.y = -1;
        CHECK(!ground.cast(under, {0, 2, 0}, MeshCollider3D{.twoSided = false}));
        CHECK(ground.cast(under, {0, 2, 0}, MeshCollider3D{}).normal.y == -1);
        // The projected center misses the tile. Contact is on its rim.
        const auto rim = ground.cast(Collider3D::sphere({8.15f, 1, .5f}, .25f), {0, -2, 0}, MeshCollider3D{});
        CHECK(rim && closeEnough(rim.normal.x, .6f) && closeEnough(rim.fraction, .4f));
    }
    {
        auto asset = lease(2);
        CollisionGeometry mirror(asset, {{}, {}, {-1, 1, 2}}, index);
        const auto sphere = Collider3D::sphere({-.5f, 1, 0}, .25f);
        CHECK(!mirror.cast(sphere, {0, -2, 0}, MeshCollider3D{.twoSided = false}));
        CHECK(mirror.cast(sphere, {0, -2, 0}, MeshCollider3D{}).fraction == .375f);
    }
    // Reuse both addresses after reloading an asset. Triangle IDs, including
    // ties at seams, must follow the new source order, not BVH traversal.
    std::rotate(faces.begin(), faces.begin() + 6, faces.end());
    compare(3, false);
    faces.back() = unsigned(points.size());
    auto invalid = lease(4);
    CHECK(!CollisionGeometry(invalid, {}, index).valid());
    CHECK(!index.heightField() && !index.hierarchy());
}

void sweptCandidates() {
    constraints::SweepCandidates candidates;
    for (unsigned i = 0; i < 128; ++i) candidates.addShot(i);
    candidates.build<3>([](unsigned i) {
        return constraints::SweepCandidates::travelled<3>(Collider3D::sphere({float(i), 0, 5}, .3f), {0, 0, -10});
    });
    CHECK(candidates.indexed());
    // Both endpoints miss the translated mesh. The swept volume touches it.
    const ModelVertex points[]{{-2, -2, 0}, {2, -2, 0}, {0, 2, 0}};
    const std::uint32_t faces[]{0, 1, 2};
    const Model model{points, faces};
    auto asset = MUST(Asset<Model>::take({Model::assetType, sizeof(Model), alignof(Model), &model, 5}));
    constraints::CollisionCache cache;
    cache.begin();
    auto* slot = cache.acquire(asset);
    CHECK(slot && slot == cache.acquire(asset));
    CollisionGeometry surface(asset, {{20, 0, 0}, {0, 90, 0}, {-2, 1, 1}}, *slot);
    SpatialBounds bounds;
    CHECK(surface.sweptBounds({.9f, 0, 0}, bounds));
    auto hits = candidates.query(bounds);
    CHECK(hits.size() == 2 && hits[0] + hits[1] == 41);
    CHECK(candidates.query(SpatialBounds::around({200, 0, 0}, {1, 1, 1})).empty());
    CHECK(candidates.query(bounds).size() == 2);
}

void hull() {
    constexpr ModelVertex vertices[]{{-1, -1, -1}, {-1, 1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, -1, 1},
                                     {-1, 1, 1},   {1, -1, 1},  {1, 1, 1},   {0, 0, 0}};
    CollisionGeometry geometry({vertices, {}});
    CHECK(geometry.valid(true));
    CHECK(!geometry.valid(false));
    auto ball = Collider3D::sphere({0, 0, 5}, .25f);
    const Vec3 motion{0, 0, -10};
    auto hit = geometry.cast(ball, motion, ConvexCollider3D{});
    CHECK(hit && closeEnough(hit.fraction, .375f) && hit.normal.z > .999f);
    ball.center.x = 1.3f;
    CHECK(!geometry.cast(ball, motion, ConvexCollider3D{}));
    ball.center.x = 1.15f;
    auto edge = geometry.cast(ball, motion, ConvexCollider3D{});
    CHECK(edge && closeEnough(edge.fraction, .38f) && closeEnough(edge.normal.x, .6f));
    auto obstacle = Collider3D::box({}, {1, 1, 1});
    auto sweep = narrow::against(ball, motion, obstacle);
    CHECK(sweep && closeEnough(sweep.fraction, edge.fraction));
}

void constraints3D() {
    RigidBody3D a{}, b{};
    Transform x{{4, 0, 0}}, y{};
    Joint3D joint;
    joint.length = 2;
    CHECK(solveJoint(joint, x, a, .1f, &y, &b));
    CHECK(closeEnough(x.position.x, 3) && closeEnough(y.position.x, 1));
    joint.kind = Joint3D::Spring;
    CHECK(solveJoint(joint, x, a, .1f));
    CHECK(a.vx < 0 && x.position.x < 3 && x.position.x > 2);
    joint.kind = Joint3D::Fixed;
    joint.targetY = 2;
    y.rotation.z = 90;
    CHECK(solveJoint(joint, x, a, .1f, &y));
    CHECK(closeEnough(x.position.x, -1) && closeEnough(x.position.y, 0) && closeEnough(a.vx, 0));
    joint.kind = Joint3D::Hinge;
    joint.axis = 3;
    CHECK(!solveJoint(joint, x, a, .1f));
    joint.axis = 1;
    CHECK(!solveJoint(joint, x, a, .1f, &x));
}

void hinge2D() {
    Transform t{{-1, 0, 7}};
    RigidBody2D body;
    Joint2D hinge;
    hinge.kind = Joint2D::Hinge;
    hinge.anchorX = 1;
    hinge.motorSpeed = 90;
    CHECK(solveJoint(hinge, t, body, 1));
    CHECK(closeEnough(t.position.x, 0) && closeEnough(t.position.y, -1) && t.position.z == 7);
    CHECK(closeEnough(t.rotation.z, 90) && closeEnough(body.vx, 1.570796f));
    hinge.maximum = 120;
    CHECK(solveJoint(hinge, t, body, 1));
    CHECK(closeEnough(t.rotation.z, 120) && closeEnough(body.vx, 0));
}
} // namespace

int main() {
    triangle();
    indexedSurfaces();
    sweptCandidates();
    hull();
    constraints3D();
    hinge2D();
}
