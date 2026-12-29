#include "Check.hpp"
#include <Alpha/Engine/AI.hpp>
#include <Alpha/Engine/FixedArchive.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::AI;
using namespace Alpha::Engine::Physics;
namespace {
void trees() {
    using enum Decision;
    using enum Node::Kind;
    constexpr Node nodes[]{{ReactiveSelector, 2},
                               {ReactiveSequence, 2}, {Task, 1}, {Task, 2},
                               {Sequence, 2}, {Invert, 1}, {Task, 3}, {Task, 4}};
    constexpr BehaviorTree tree(nodes);
    static_assert(tree.valid());
    constexpr Node bad[]{{Selector, 2}, {Task, 1}}, extra[]{{Task, 1}, {Task, 2}}, empty[]{{Invert, 0}};
    static_assert(!BehaviorTree(bad).valid() && !BehaviorTree(extra).valid() && !BehaviorTree(empty).valid());
    struct Guard {
        BehaviorState state;
        Blackboard<4> board;
    } guard;
    CHECK(guard.board.set(0, false));
    CHECK(guard.board.set(1, Vec3{10, 11, 12}));
    CHECK(guard.board.set(2, std::uint64_t{0x100000001ull}));
    CHECK(!guard.board.set(3, float(__builtin_nanf(""))));
    CHECK(guard.board.set(3, 1.f));
    CHECK(!guard.board.set(1, true) && !guard.board.set(4, true));
    float wrong{};
    CHECK(!guard.board.get(1, wrong) && !guard.board.get(4, wrong));
    unsigned trace{}, aborted{};
    auto run = [&](unsigned id, bool resumed) {
        trace = trace * 10 + id;
        bool alarm{};
        CHECK(guard.board.get(0, alarm));
        if (id == 1) return alarm ? Success : Failure;
        if (id == 2) return resumed ? Success : Running;
        if (id == 3) return Failure;
        return Running;
    };
    auto tick = [&] {
        trace = 0;
        return tree.tick(guard.state, run, [&](unsigned id) { aborted = id; });
    };
    CHECK(tick() == Running && trace == 134);
    unsigned char bytes[512]{};
    FixedWriter out(bytes, sizeof(bytes), 42);
    MUST(out.write(guard));
    guard = {};
    CHECK(!guard.board.erase(0));
    FixedReader in(bytes, MUST(out.finish()), 42);
    MUST(in.read(guard));
    MUST(in.finish());
    std::uint64_t key{};
    Vec3 p{};
    CHECK(guard.board.get(2, key) && key == 0x100000001ull);
    CHECK(guard.board.get(1, p) && p.z == 12 && guard.board.erase(1));
    CHECK(tick() == Running && trace == 14 && !aborted);
    CHECK(guard.board.set(0, true));
    CHECK(tick() == Running && trace == 12 && aborted == 4);
    CHECK(tick() == Success && trace == 12);
    guard.state.running = 0;
    CHECK(tick() == Invalid && !trace);
    guard.state.running = 99;
    CHECK(tick() == Invalid && !trace);
}
void perception() {
    Collider3D items[]{Collider3D::box({2, 0, 0}, {.2f, 1, 1}, 100), Collider3D::sphere({}, .3f, 99),
                       Collider3D::sphere({4, 0, 0}, .3f, 10)};
    items[0].layer = 2;
    Queries3D world(items);
    Stimulus targets[]{{99, {}}, {10, {4, 0, 0}}, {11, {-1, 0, 0}, 1}, {12, {1, 0, 0}, 0, 2}};
    Perception sensor{.targets = 1};
    auto observe = [&] { return sensor.update(world, 99, {}, {2, 0, 0}, targets); };
    auto found = observe();
    CHECK(found.id == 11 && found.sense == Observation::Sound);
    sensor.occluders = 1;
    found = observe();
    CHECK(found.id == 10 && found.sense == Observation::Sight);
    targets[1].position = {0, 0, 5};
    sensor.hearing = 0;
    CHECK(!observe());
    auto memory = sensor.update(world, 99, {}, {1, 0, 0}, targets, found, 1);
    CHECK(memory.sense == Observation::Memory && memory.position.x == 4 && memory.age == 1);
    CHECK(!sensor.update(world, 99, {}, {1, 0, 0}, targets, memory, 1));
    const Queries2D flat({});
    Stimulus equal[]{{22, {4, 0, 0}}, {10, {4, 0, 7}}};
    CHECK(sensor.update(flat, 99, {}, {1, 0, 0}, equal).id == 10);
    sensor.sight = 3;
    CHECK(!sensor.update(flat, 99, {}, {1, 0, 0}, equal));
}
void avoidance() {
    const Queries3D empty({});
    Agent self{1}, moving[]{self, {2, {3, 0, 0}, {-2, 0, 0}}};
    const Vec3 desired{2, 0, 0};
    Avoidance local;
    auto avoid = local.steer(empty, self, desired, moving);
    CHECK(!avoid.blocked && avoid.velocity.z != 0 && avoid.velocity.x > 0);
    CHECK(query::length(avoid.velocity) <= 2.001f);
    for (unsigned i = 0; i <= 100; ++i) {
        float dt = i * .01f;
        auto p = query::mul(avoid.velocity, dt);
        auto q = query::add(moving[1].position, query::mul(moving[1].velocity, dt));
        CHECK(query::length(query::sub(p, q)) >= .65f);
    }
    moving[1].position.y = 4;
    CHECK(local.steer(empty, self, desired, moving).velocity.x == 2);
    moving[1] = {2, {1, 0, 0}, {3, 0, 0}};
    CHECK(local.steer(empty, self, desired, moving).velocity.x == 2);
    Collider2D walls[]{Collider2D::sphere({1.5f, 0}, .3f, 7)};
    Queries2D flat(walls);
    auto detour = local.steer(flat, self, desired);
    CHECK(!detour.blocked && detour.velocity.y != 0 && detour.velocity.x > 0);
    CHECK(!flat.sphereCast({}, {detour.velocity.x, detour.velocity.y}, self.radius));
    walls[0].center = {};
    auto blocked = local.steer(flat, self, desired);
    CHECK(blocked.blocked && blocked.safeTime == 0 && !query::length(blocked.velocity));
    local.obstacles = 0;
    CHECK(local.steer(flat, self, desired).velocity.x == 2);
    local.horizon = 0;
    CHECK(local.steer(flat, self, desired).blocked);
}
}
int main() {
    trees();
    perception();
    avoidance();
}
