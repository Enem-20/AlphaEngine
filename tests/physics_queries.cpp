#include "Check.hpp"
#include <Alpha/Engine/CharacterController3D.hpp>
#include <Alpha/Engine/NavMesh.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

namespace {
bool near(float a, float b, float epsilon = .002f) { return std::abs(a - b) < epsilon; }
struct TestObject {
    Transform pose;
    Rectangle rect;
    RigidBody2D flat;
    RigidBody3D solid;
    ColliderSize size;
    bool enabled{true};
    bool active() const { return enabled; }
    unsigned id() const { return 100; }
    const Transform& transform() const { return pose; }
    template <class T> const T* getComponent() const {
        if constexpr (std::is_same_v<T, Rectangle>) return &rect;
        if constexpr (std::is_same_v<T, RigidBody2D>) return &flat;
        if constexpr (std::is_same_v<T, RigidBody3D>) return &solid;
        if constexpr (std::is_same_v<T, ColliderSize>) return &size;
    }
};
void queries() {
    Collider2D items[]{Collider2D::box({6, 0}, {1, 1}, 1), Collider2D::sphere({3, 0}, 1, 2)};
    items[1].layer = 2;
    const Queries2D world(items);
    auto hit = world.raycast({0, 0}, {10, 0});
    CHECK(hit && hit.id == 2 && near(hit.distance, 2) && near(hit.normal.x, -1));
    CHECK(world.raycast({0, 0}, {10, 0}, {.mask = 1}).id == 1);
    CHECK(world.raycast({0, 0}, {10, 0}, {.ignore = 2}).id == 1);
    CHECK(!world.raycast({0, 0}, {1.9f, 0}));
    CHECK(!world.raycast({0, 0}, {}));
    CHECK(!world.sphereCast({0, 0}, {10, 0}, -1));
    CHECK(!world.capsuleCast({0, 0}, {10, 0}, 1, -1));
    CHECK(near(world.sphereCast({0, 0}, {10, 0}, .5f).distance, 1.5f));
    auto edge = world.sphereCast({0, 1.4f}, {10, 0}, .5f, {.mask = 1});
    CHECK(edge && near(edge.distance, 4.7f) && near(edge.normal.y, .8f));
    CHECK(!world.sphereCast({0, 1.51f}, {10, 0}, .5f));
    QueryHit<2> result[1];
    CHECK(world.overlap({4, 0}, 2, result) == 2 && result[0].id == 1);
    CHECK(world.overlap({4, 0}, 2, {}, QueryFilter{.mask = 2}) == 1);
    items[0].rotation.z = 45;
    CHECK(near(world.raycast({0, 0}, {10, 0}, {.mask = 1}).distance, 6 - std::sqrt(2.f)));
    TestObject object;
    object.pose.scale = {1, 4, 1};
    object.solid.capsule = true;
    Collider3D body[1];
    CHECK(body[0].capture(object));
    CHECK(near(body[0].radius, .5f) && near(body[0].half.y, 1.5f));
    Queries3D space(body);
    CHECK(near(space.raycast({0, 5, 0}, {0, -10, 0}).distance, 3));
    CHECK(near(space.sphereCast({0, 0, 5}, {0, 0, -100}, .25f).distance, 4.25f));
    CHECK(near(space.capsuleCast({0, 5, 0}, {0, -10, 0}, .5f, 3).distance, 1.5f));
    CHECK(!space.overlap({.49f, 1.99f, 0}, .05f));
    object.rect = {10, 2};
    object.flat.capsule = true;
    CHECK(items[0].capture(object));
    CHECK(near(items[0].half.x, 4) && near(items[0].radius, 1));
    object.size = {4, 2, 1};
    CHECK(items[0].capture(object) && near(items[0].half.x, 1));
    CHECK(body[0].capture(object) && near(body[0].half.y, .5f));
    object.enabled = false;
    CHECK(!items[0].capture(object));
}
void controller() {
    const CharacterController3D player;
    CHECK(player.valid());
    CHECK(!CharacterController3D{.height = .1f}.valid());
    const Vec3 start{0, .9f, 0};
    Collider3D items[]{Collider3D::box({0, -.5f, 0}, {50, .5f, 50}, 1), Collider3D::box({2, .1f, 0}, {1, .1f, 2}, 2)};
    const Queries3D world(items);
    const auto step = player.move(world, start, {1.5f, 0, 0});
    CHECK(step.grounded && step.stepped && near(step.position.y, 1.101f) && step.ground == 2);
    items[1] = Collider3D::box({2, .3f, 0}, {1, .3f, 2}, 3);
    auto wall = player.move(world, start, {4, 0, 1});
    CHECK(wall.hitWall && !wall.stepped && near(wall.position.x, .65f) && near(wall.position.z, 1));
    CHECK(player.move(world, start, {2, 0, 0}, {.ignore = 3}).position.x > 1.99f);
    auto falling = player.move(world, {0, 30, 0}, {0, -100, 0});
    CHECK(falling.grounded && near(falling.position.y, .901f));
    auto jump = player.move(world, start, {0, .04f, 0});
    CHECK(!jump.grounded && near(jump.position.y, .94f));
    auto recovered = player.move(world, {0, .8f, 0}, {});
    CHECK(recovered.grounded && near(recovered.position.y, .901f));
    items[1] = Collider3D::box({0, 2.5f, 0}, {1, .5f, 1});
    auto ceiling = player.move(world, start, {0, 2, 0});
    CHECK(ceiling.hitCeiling && near(ceiling.position.y, 1.099f));
    Collider3D ramp[]{Collider3D::box({}, {10, .1f, 3})};
    ramp[0].rotation.z = 30;
    Queries3D slope(ramp);
    auto standing = player.move(slope, {0, 4, 0}, {0, -3, 0});
    CHECK(standing.grounded && near(standing.groundNormal.y, .866f));
    auto climb = player.move(slope, standing.position, {1, 0, 0});
    CHECK(climb.grounded && climb.position.y > standing.position.y + .35f);
    ramp[0].rotation.z = 70;
    auto steep = player.move(slope, {-2, .91f, 0}, {3, 0, 0});
    CHECK(!steep.grounded && steep.hitWall && near(steep.position.y, .91f));
}
void navigation() {
    const Vec3 center{0, 0, 0}, a{-3, 0, -3}, b{3, 0, -3}, c{3, 0, 3}, d{-3, 0, 3};
    NavTriangle cells[]{{{a, b, center}}, {{b, c, center}}, {{c, d, center}}, {{d, a, center}}};
    CHECK(connectNavMesh(cells));
    NavMesh mesh(cells);
    NavVisit scratch[4];
    Vec3 path[9];
    const Vec3 start{0, 0, -2}, goal{0, 0, 2};
    CHECK(mesh.locate(start) == 0 && mesh.locate(goal) == 2);
    CHECK(mesh.findPath(start, goal, {}, path).status == NavPath::Status::NeedScratch);
    CHECK(mesh.findPath(start, goal, scratch, {}).status == NavPath::Status::NeedWaypoints);
    CHECK(mesh.findPath(start, {10, 0, 0}, scratch, path).status == NavPath::Status::Outside);
    CHECK(mesh.findPath(start, goal, scratch, path));
    CHECK(path[2].x > 0);
    Collider3D blockers[]{Collider3D::box({2, 1, 0}, {.5f, 1, .5f}), Collider3D::box({5, 1, 0}, {.5f, 1, .5f})};
    const Queries3D obstacles(blockers);
    auto detour = mesh.findPath(start, goal, scratch, path, NavObstacles{obstacles});
    CHECK(detour && detour.size == 5 && path[2].x < 0 && near(path[4].z, 2));
    blockers[1].center.x = -2;
    CHECK(mesh.findPath(start, goal, scratch, path, NavObstacles{obstacles}).status == NavPath::Status::Blocked);
    blockers[0] = Collider3D::sphere({0, .5f, -1.25f}, .1f);
    auto dodge = mesh.steer(start, {0, 0, 1}, NavObstacles{obstacles});
    CHECK(std::abs(dodge.x) > .5f && dodge.z > .5f);
    NavTriangle invalid[]{{{a, a, c}}};
    CHECK(!connectNavMesh(invalid));
}
} // namespace

int main() {
    queries();
    controller();
    navigation();
    return 0;
}
