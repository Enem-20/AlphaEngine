#pragma once
#include <Alpha/Engine/Levels/Geometry.hpp>

namespace Gameplay::Layout {
using namespace Alpha::Engine::Levels;
inline constexpr unsigned capacity = 3, count = 1;
inline constexpr Property settings[]{{"speed", 2}, {"chaseSpeed", 3}, {"minDot", -1}, {"targets", 2}};
inline constexpr Property patrol[]{{"count", 2}, {"x1", 2}, {"x2", -2}, {"pingPong", 1}};
inline constexpr Property target[]{{"layer", 2}};
inline constexpr Property fixed[]{{"fixed", 1}};
inline constexpr Property cadence[]{{"hiddenInterval", 5}, {"farDistance", 25}};
inline constexpr Component guard[]{{"Npc", settings, 4}, {"Patrol", patrol, 4}, {"AdaptiveUpdate", cadence, 2}};
inline constexpr Property motion[]{{"gravity", 0}, {"speed", 1}};
inline constexpr Property animator[]{{"rig", "Hero"}};
inline constexpr Component player[]{{"NpcTarget", target, 1}, {"CharacterMotor", motion, 2},
                                    {"Animator", animator, 1}, {"MotionLink", nullptr, 0}};
inline constexpr Property obstacle[]{{"radius", .25f}};
inline constexpr Property link[]{{"kind", 1}, {"y2", 3}, {"enabled", 0}};
inline constexpr Component wall[]{{"RigidBody3D", fixed, 1}, {"NavObstacle", obstacle, 1}, {"NavLink", link, 3}};
inline constexpr Placement objects[]{
    {.name="Guard", .role=Role::Empty3D, .components=guard, .componentCount=3},
    {.name="Player", .role=Role::Empty3D, .components=player, .componentCount=4},
    {.name="Wall", .role=Role::Empty3D, .components=wall, .componentCount=3}
};
inline constexpr unsigned ids[]{20, 40, 60};
inline constexpr Level levels[count]{{.name="Patrol", .objects=objects, .count=capacity, .sourceIds=ids}};
}
