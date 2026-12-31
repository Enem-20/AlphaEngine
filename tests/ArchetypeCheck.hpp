#pragma once
#include <Alpha/Engine/Archetype.hpp>

// Shared by the PS1 scene test and the freestanding 68000 runtime.
namespace test {
bool checkArchetype(auto& jobs) {
    struct Point { short x; };
    struct Step { short dx; };
    Alpha::Engine::Archetype<5, Point, Step> moving;
    Alpha::Engine::Archetype<5, Point> parked;
    static_assert(std::is_trivially_copyable_v<decltype(moving)>);
#if ALPHA_HAS_STATIC_REFLECTION
    using Table = decltype(moving);
    static_assert(std::meta::bases_of(^^Table, std::meta::access_context::unchecked()).empty());
#endif
    for (unsigned i = 0; i < 5; ++i)
        if (!moving.insert(i, {short(i)}, {2})) return false;
    if (!moving.moveTo(1, parked)) return false;
    if (!moving.template parallelEach<Point, Step>(jobs, [](Point& p, const Step& s) { p.x += s.dx; }, 3)) return false;
    if (!parked.moveTo(1, moving, Step{-1})) return false;
    for (unsigned i = 0; i < 5; ++i) {
        auto* p = moving.template get<Point>(i);
        if (!p || p->x != (i == 1 ? 1 : int(i) + 2)) return false;
    }
    return moving.size() == 5 && !parked.size();
}
}
