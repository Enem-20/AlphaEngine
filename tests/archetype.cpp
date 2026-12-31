#include "Check.hpp"
#include "NoAllocations.hpp"
#include <Alpha/Engine/Archetype.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#include <atomic>
#include <utility>

using namespace Alpha::Engine;

namespace {
struct Position { int x{}; };
struct Velocity { int dx{}; };
struct Color { unsigned value{}; };
using Moving = Archetype<3, Position, Velocity>;
using Static = Archetype<3, Color, Position>;
static_assert(Moving::capacity == 3 && Moving::hasComponentType<Velocity> && !Static::hasComponentType<Velocity>);
static_assert(std::is_trivially_copyable_v<Moving>);
static_assert(std::is_standard_layout_v<Moving>);
struct Throwing { Throwing() noexcept(false); };
template<class... T> concept ValidTable = requires { typename Archetype<3, T...>; };
template<class T> concept HasVelocity = requires(T& table) {
    table.template column<Velocity>();
    table.template get<Velocity>(0);
};
static_assert(ValidTable<Position> && !ValidTable<> && !ValidTable<Position, Position>);
static_assert(!ArchetypeComponent<Throwing> && !ValidTable<const Position>);
static_assert(HasVelocity<Moving> && !HasVelocity<Static>);

struct alignas(16) Vector { int x; };
using Mixed = Archetype<1, unsigned char, Vector, short>;
#if ALPHA_HAS_STATIC_REFLECTION
static_assert(std::meta::bases_of(^^Moving, std::meta::access_context::unchecked()).empty());
static_assert(sizeof(Mixed) == 32);
#endif
static_assert([] {
    Mixed table;
    if (!table.insert(0, 7, {11}, 8)) return false;
    table.each<Vector, unsigned char>([](auto& v, auto n) { v.x += n; });
    return table.get<Vector>(0)->x == 18 && table.column<short>()[0] == 8 &&
           table.slots()[0] == 0 && table.remove(0) && table.size() == 0;
}());

constexpr bool transfer() {
    Moving moving;
    Static parked;
    if (!moving.insert(1, {3}, {5}) || !moving.insert(0, {8}, {-1}) || !moving.insert(2, {2}, {3})) return false;
    if (moving.insert(1, {}, {}) || moving.insert(3, {}, {}) || moving.get<Position>(3)) return false;
    moving.each<Position, Velocity>([](Position& p, const Velocity& v) { p.x += v.dx; });
    if (!moving.moveTo(0, parked, Color{7}) || moving.contains(0) || moving.size() != 2) return false;
    if (parked.get<Position>(0)->x != 7 || parked.get<Color>(0)->value != 7) return false;
    if (moving.slots()[1] != 2 || moving.get<Position>(2)->x != 5 || moving.get<Velocity>(2)->dx != 3) return false;
    if (!parked.moveTo(0, moving, Velocity{9}) || !moving.remove(1) || moving.remove(1)) return false;
    return !parked.size() && moving.get<Velocity>(0)->dx == 9 && moving.slots()[0] == 0;
}
static_assert(transfer());

void rejected() {
    Moving source;
    Archetype<2, Position> destination;
    CHECK(source.insert(2, {1}, {2}) && source.insert(0, {5}, {9}));
    CHECK(destination.insert(0, {8}));
    CHECK(!source.moveTo(2, destination) && !source.moveTo(0, destination) && !source.moveTo(1, destination));
    CHECK(source.size() == 2 && destination.size() == 1 && source.get<Velocity>(0)->dx == 9);
    CHECK(destination.get<Position>(0)->x == 8 && !source.moveTo(0, source));
    Archetype<3, Velocity, Position, Color> all;
    CHECK(destination.moveTo(0, all, Color{19}, Velocity{28}));
    CHECK(!all.insert(0, {}, {}, {}));
    const auto& view = all;
    static_assert(std::is_same_v<decltype(view.column<Color>()), std::span<const Color>>);
    static_assert(std::is_same_v<decltype(view.get<Velocity>(0)), const Velocity*>);
    int sum = 0;
    view.each<Velocity, Position>([&](const Velocity& v, const Position& p) { sum += v.dx + p.x; });
    CHECK(sum == 36 && view.column<Color>().size() == 1 && view.column<Color>()[0].value == 19);
    all.clear();
    CHECK(!all.contains(0) && all.slots().empty() && all.column<Color>().empty());
    CHECK(all.insert(0, {}, {}, {}));
}

template<unsigned N>
void boundary() {
    Archetype<N, Position> table;
    for (unsigned i = 0; i < N; ++i) CHECK(table.insert(i, {int(i)}));
    CHECK(table.template get<Position>(N - 1)->x == int(N - 1));
    for (unsigned i = 0; i < N; i += 2) CHECK(table.remove(i));
    for (unsigned i = 0; i < table.size(); ++i) {
        const unsigned slot = table.slots()[i];
        CHECK(slot % 2 && table.template column<Position>()[i].x == int(slot));
        CHECK(table.template get<Position>(slot) == &table.template column<Position>()[i]);
    }
}

void parallel(auto& jobs) {
    constexpr int count = 4113;
    Archetype<count, Position, Velocity> table;
    MUST((table.parallelEach<Position>(jobs, [](Position&) { CHECK(false); })));
    for (int i = 0; i < count; ++i) CHECK(table.insert(i, {i}, {i + 1}));
    MUST((table.parallelEach<Velocity, Position>(jobs,
        [](const Velocity& v, Position& p) { p.x += v.dx; })));
    CHECK(jobs.lastDispatch().participants == jobs.workerCount());
    std::atomic_int sum{};
    MUST(std::as_const(table).parallelEach<Position>(jobs, [&](const Position& p) { sum += p.x; }, 47));
    CHECK(sum == count * count);
    for (int i = 0; i < count; ++i) CHECK(table.get<Position>(i)->x == i + i + 1);
}
}

int main() {
    test::withoutAllocations([] {
        Archetype<1024, Position, Velocity> moving;
        Archetype<1024, Position> stopped;
        for (unsigned i = 0; i < moving.capacity; ++i)
            CHECK(moving.insert(i, {int(i)}, {1}));
        for (unsigned frame = 0; frame < 120; ++frame) {
            moving.each<Position, Velocity>([](Position& p, const Velocity& v) { p.x += v.dx; });
            for (unsigned i = frame % 8; i < moving.capacity; i += 8) {
                if (moving.contains(i)) CHECK(moving.moveTo(i, stopped));
                else CHECK(stopped.moveTo(i, moving, Velocity{1}));
            }
        }
        CHECK(moving.size() == 0 && stopped.size() == stopped.capacity && stopped.get<Position>(0)->x == 57);
        stopped.clear();
    });
    CHECK(transfer());
    rejected();
    boundary<255>();
    boundary<256>();
    GameJobs inlineJobs;
    parallel(inlineJobs);
    auto jobs = MUST(Jobs::create(3));
    parallel(jobs);
}
