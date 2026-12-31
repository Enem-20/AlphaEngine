#include <Alpha/Engine/Physics.hpp>
#include <Alpha/Engine/PhysicsJoints.hpp>
#include <Alpha/Engine/PhysicsQueries.hpp>
#include <Alpha/Engine/FixedArchive.hpp>

using namespace Alpha::Engine::MegaDrive;

namespace {
static_assert(sizeof(Physics2D<64>) + sizeof(Physics3D<64>) < 7 * 1024);
static_assert(Fixed(1.5f) == Fixed::fromRaw(96));
static_assert((Fixed(4) / Fixed(8)).raw() == 32);
static_assert((Fixed(511) + Fixed(1)).raw() == 32767);
static_assert((Fixed(-511) * Fixed(2)).raw() == -32767);
static_assert((-Fixed(-512)).raw() == 32767);
static_assert((Fixed(-1.5f)).integer() == -1);

// Both native and qemu user-mode process exit status use the low byte.
#define CHECK(condition) do { if (!(condition)) return 1 + (__LINE__ - 1) % 255; } while (false)

int arithmetic() {
    // Use variable divisors to exercise the MC68000 instruction as well as
    // the portable constexpr path. Include both signs and quotient overflow.
    volatile int values[]{-32767, -2000, -512, -1, 0, 1, 63, 64, 511, 512, 32767};
    for (int a : values) {
        for (int b : values) {
            const auto x = Fixed::fromRaw(a), y = Fixed::fromRaw(b);
            CHECK(x / y == Fixed::fromRaw(b ? a * Fixed::one / b : 0));
            CHECK(x * y == Fixed::fromRaw(a * b / Fixed::one));
        }
    }
    for (int n = 0; n <= 32767; ++n) {
        const int r = squareRoot(Fixed::fromRaw(n)).raw();
        CHECK(r * r <= n * Fixed::one && (r + 1) * (r + 1) > n * Fixed::one);
    }
    return 0;
}

int archive() {
    using namespace Alpha::Engine;
    unsigned char bytes[64]{};
    Body3D source{}, copy{};
    source.position[0] = Fixed(200);
    source.velocity[2] = Fixed(-2.5f);
    source.half[1] = Fixed(7);
    source.sensor = true;
    source.layer = 8;
    auto size = saveFixed(bytes, sizeof(bytes), source);
    CHECK(size && *size == FixedWriter::headerSize + 45);
    CHECK(loadFixed(bytes, *size, copy) && copy.position[0] == source.position[0]);
    CHECK(copy.velocity[2] == source.velocity[2] && copy.half[1] == source.half[1]);
    CHECK(copy.sensor && copy.layer == 8);

    // Well-formed checksum and schema, but the value is outside Q10.6's
    // symmetric range. Decoding leaves the destination intact.
    FixedWriter writer(bytes, sizeof(bytes), fixedSchema<Fixed>());
    CHECK(writer.tryWrite(short(-32768)));
    auto length = writer.finish();
    Fixed scalar(12);
    CHECK(length && !loadFixed(bytes, *length, scalar) && scalar == Fixed(12));
    return 0;
}

template <unsigned D> int rigidBodies() {
    Alpha::Engine::Physics::PortableWorld<D, 3> world;
    auto* ground = world.add();
    auto* ball = world.add();
    auto* box = world.add();
    CHECK(ground && ball && box && !world.add());
    ground->inverseMass = Fixed{};
    for (unsigned axis = 0; axis < D; ++axis) {
        ground->half[axis] = Fixed(160);
        box->half[axis] = Fixed(4);
    }
    ground->half[1] = Fixed(2);
    ground->position[1] = Fixed(102);
    ball->radius = Fixed(4);
    ball->position[0] = Fixed(20);
    ball->position[1] = Fixed(48);
    box->position[0] = Fixed(72);
    box->position[1] = Fixed(56);
    box->velocity[0] = Fixed(1);
    world.gravity[1] = Fixed(.25f);
    for (unsigned frame = 0; frame < 60; ++frame) world.step(Fixed(1));
    CHECK(ground->position[1] == Fixed(102));
    CHECK(ball->position[1] == Fixed(96) && box->position[1] == Fixed(96));
    CHECK(box->position[0] > Fixed(72) && box->velocity[0] == Fixed{});
    CHECK(world.remove(ground) && !world.remove(ground));
    world.reset();
    CHECK(!world.size());
    world.gravity[1] = Fixed{};
    auto& a = *world.add();
    auto& b = *world.add();
    a.radius = b.radius = Fixed(4);
    a.half[1] = b.half[1] = Fixed(2);
    b.position[D - 1] = Fixed(D == 2 ? 12 : 8);
    a.velocity[D - 1] = Fixed(2);
    b.velocity[D - 1] = Fixed(-1);
    a.restitution = Fixed(1);
    world.step(Fixed(1));
    CHECK(a.velocity[D - 1] == Fixed(-1) && b.velocity[D - 1] == Fixed(2));
    CHECK(world.remove(&b) && world.add() == &b && b.radius == Fixed{});
    CHECK(world.remove(&b));
    a.damping = Fixed(1);
    a.velocity[0] = Fixed(4);
    world.step(Fixed{});
    CHECK(a.position[0] == Fixed{});
    world.step(Fixed(1));
    CHECK(a.position[0] == Fixed(2));
    return 0;
}

int sensors() {
    Physics2D<3> world;
    auto& ship = *world.add();
    auto& gem = *world.add();
    ship.half[0] = ship.half[1] = gem.half[0] = gem.half[1] = Fixed(7);
    gem.position[0] = Fixed(15);
    gem.inverseMass = Fixed{};
    gem.sensor = true;
    gem.layer = 2;
    ship.velocity[0] = Fixed(2);
    int hits = 0;
    bool ok = false;
    auto touch = [&](const Body2D& a, const Body2D& b, const Contact2D& hit) {
        ++hits;
        const auto count = world.overlap(a, [&](const Body2D& body, const Contact2D& event) {
            ok = &body == &b && hit.depth == event.depth && !world.remove(&ship);
        });
        world.reset();
        world.step(Fixed(1));
        ok = ok && count == 1 && !world.add() && world.size() == 2;
    };
    world.step(Fixed(1), touch);
    CHECK(ok && hits == 1 && ship.position[0] == Fixed(2));
    ship.mask = 1;
    world.step(Fixed(1), touch);
    CHECK(hits == 1 && ship.position[0] == Fixed(4));
    CHECK(!world.overlap(gem, [](const auto&, const auto&) {}));
    ship.position[0] = Fixed(306);
    ship.position[1] = Fixed(20);
    ship.velocity[1] = Fixed(1);
    ship.restitution = Fixed(.5f);
    CHECK(constrain(ship, 0, 304, 24, 184));
    CHECK(ship.position[0] == Fixed(304) && ship.position[1] == Fixed(24));
    CHECK(ship.velocity[0] == Fixed(-1) && ship.velocity[1] == Fixed(1));
    CHECK(!constrain(ship, 0, 304, 24, 184));
    world.reset();
    auto* edge = world.add();
    CHECK(!edge->edge({}, {}, {}, {}));
    CHECK(edge->edge({}, {}, Fixed(32), Fixed(32)));
    Body2D probe;
    probe.position[0] = Fixed(4);
    probe.position[1] = Fixed(8);
    probe.radius = Fixed(2);
    CHECK(world.overlap(probe, [](const auto&, const auto&) {}) == 0);
    probe.radius = Fixed(4);
    CHECK(world.overlap(probe, [](const auto&, const auto&) {}) == 1);
    return 0;
}

template <unsigned D> int queries() {
    using Q = PhysicsQueries<D>;
    using Point = typename Q::Point;
    using Body = Alpha::Engine::Physics::PortableBody<D, Fixed>;
    Body bodies[2]{};
    auto& far = bodies[0];
    auto& near = bodies[1];
    near.position[0] = Fixed(6);
    far.position[0] = Fixed(12);
    near.sensor = true;
    near.layer = 4;
    near.user = 23;
    near.half[0] = far.half[0] = Fixed(2);
    const Point end{Fixed(16)};
    auto hit = Q::segment(bodies, {}, end);
    CHECK(hit && hit.body == &near && hit.fraction == 16384 && hit.point[0] == Fixed(4));
    CHECK(hit.normal[0] == Fixed(-1) && Q::segment(bodies, end, {}).normal[0] == Fixed(1));
    CHECK(Q::segment(bodies, {}, end, {.ignore = 23}).body == &far);
    CHECK(Q::segment(bodies, {}, end, {.sensors = false}).body == &far);
    CHECK(Q::segment(bodies, {}, end, {.mask = 1}).body == &far);
    CHECK(!Q::segment(bodies, {}, end, {.mask = 2}));
    CHECK(!Q::segment(bodies, {}, {}));
    CHECK(Q::segment(bodies, {Fixed(5)}, {Fixed(5)}).body == &near);
    CHECK(Q::segment(bodies, {}, {Fixed(4)}).fraction == 65536);
    CHECK(!Q::segment(bodies, {}, {Fixed::fromRaw(255)}));

    near = {};
    near.radius = Fixed(5);
    Point start{Fixed(-11)}, goal{Fixed(10)};
    start[D - 1] = goal[D - 1] = Fixed(5);
    hit = Q::segment(near, start, goal);
    CHECK(hit && hit.point[0] == Fixed{} && hit.normal[D - 1] == Fixed(1));
    start[D - 1] = goal[D - 1] = Fixed::fromRaw(321);
    CHECK(!Q::segment(near, start, goal));
    start[D - 1] = goal[D - 1] = Fixed(4);
    hit = Q::raycast(near, start, {Fixed(16)});
    CHECK(hit && hit.fraction == 32768 && hit.point[0] == Fixed(-3));
    near.half[D - 1] = Fixed(5);
    CHECK(Q::segment(near, start, goal).point[0] == Fixed(-5));
    near.half[0] = Fixed(2);
    CHECK(Q::segment(near, start, goal).point[0] == Fixed(-7));

    // Opposite limits exercise the full 65534-unit span. A 32-bit sum of
    // squares would wrap here, as would a naive 64-bit discriminant.
    near = {};
    near.radius = Fixed(511);
    for (unsigned i = 0; i < D; ++i) {
        start[i] = Fixed::fromRaw(-32767);
        goal[i] = Fixed::fromRaw(32767);
    }
    hit = Q::segment(near, start, goal);
    CHECK(hit && hit.point[0] == hit.point[D - 1]);
    // x = -511 * 64 / sqrt(D), allowing one raw unit after Q16 time rounding.
    const int error = hit.point[0].raw() + (D == 2 ? 23125 : 18882);
    CHECK(error >= -1 && error <= 1);
    CHECK(hit.fraction == (D == 2 ? 9642 : 13886));

    Alpha::Engine::Physics::PortableWorld<D, 2> world;
    auto* copy = world.add();
    *copy = near;
    CHECK(Q::segment(world, start, goal).body == copy);
    return 0;
}

int edgeQueries() {
    Body2D edge;
    CHECK(edge.edge(Fixed(-10), Fixed(10), Fixed(10), Fixed(-10)));
    auto hit = Queries2D::segment(edge, {Fixed(-5)}, {Fixed(5)});
    CHECK(hit && hit.fraction == 32768 && hit.normal[0] < Fixed{} && hit.normal[1] < Fixed{});
    CHECK(!Queries2D::segment(edge, {Fixed(-5), Fixed(4)}, {Fixed(5), Fixed(-6)}));
    CHECK(Queries2D::segment(edge, {Fixed(-20), Fixed(20)}, {}).fraction == 32768);
    CHECK(!Queries2D::segment(edge, {Fixed(-20), Fixed(20)}, {Fixed(-11), Fixed(11)}));
    return 0;
}

template <unsigned D> int joints() {
    using Body = Alpha::Engine::Physics::PortableBody<D, Fixed>;
    Body a{}, b{};
    Joint<D> j;
    j.length = Fixed(5);
    a.position[0] = Fixed(6);
    a.position[D - 1] = Fixed(8);
    a.velocity[0] = Fixed(3);
    a.velocity[D - 1] = Fixed(4);
    CHECK(solveJoint(j, a) && a.position[0] == Fixed(3) && a.position[D - 1] == Fixed(4));
    CHECK(a.velocity[0] == Fixed{} && a.velocity[D - 1] == Fixed{});
    j.kind = Joint<D>::Pin;
    j.anchor[0] = Fixed(1);
    j.target[0] = Fixed(8);
    b.inverseMass = Fixed(3);
    a.velocity[0] = Fixed(4);
    CHECK(solveJoint(j, a, Fixed(1), &b));
    CHECK(a.position[0] == Fixed(4) && b.position[0] == Fixed(-3));
    CHECK(a.velocity[0] == Fixed(3) && a.velocity[0] == b.velocity[0]);
    CHECK(a.position[D - 1] == b.position[D - 1]);
    CHECK(!solveJoint(j, a, Fixed(1), &a));
    CHECK(!solveJoint(j, a, Fixed{}));
    j.target[D - 1] = Fixed(511);
    j.anchor[D - 1] = Fixed(-1);
    CHECK(!solveJoint(j, a) && a.position[0] == Fixed(4)); // no partial update

    j = {};
    a = {};
    b = {};
    b.inverseMass = Fixed{};
    CHECK(solveJoint(j, a, Fixed(1), &b) && a.position[0] == Fixed(1));
    j.kind = Joint<D>::Spring;
    j.stiffness = Fixed(1);
    j.damping = Fixed{};
    a.position[0] = Fixed(9);
    CHECK(!solveJoint(j, a, Fixed(2)));
    CHECK(solveJoint(j, a, Fixed(1), &b));
    CHECK(a.position[0] == Fixed(5) && a.velocity[0] == Fixed(-4));
    CHECK(b.position[0] == Fixed{} && b.velocity[0] == Fixed{});
    return 0;
}

int run() {
    if (auto error = arithmetic()) return error;
    if (auto error = archive()) return error;
    if (auto error = rigidBodies<2>()) return error;
    if (auto error = rigidBodies<3>()) return error;
    if (auto error = queries<2>()) return error;
    if (auto error = queries<3>()) return error;
    if (auto error = edgeQueries()) return error;
    if (auto error = joints<2>()) return error;
    if (auto error = joints<3>()) return error;
    return sensors();
}
}

#if defined(__m68k__)
// Exit the freestanding test process in qemu-m68k user mode.
extern "C" void _start() {
    register int status asm("d1") = run();
    register int exitCall asm("d0") = 1;
    asm volatile("trap #0" :: "d"(status), "d"(exitCall) : "memory");
    __builtin_unreachable();
}
#else
int main() { return run(); }
#endif
