#include "Check.hpp"
#include <Alpha/Engine/CollisionGeometry.hpp>
#include <Alpha/Engine/PhysicsJoints.hpp>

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
    hull();
    constraints3D();
    hinge2D();
}
