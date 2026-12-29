#pragma once
#include <Alpha/Engine/Levels/Geometry.hpp>

namespace Gameplay::Layout {
using namespace Alpha::Engine::Levels;
inline constexpr unsigned capacity = 10, count = 1;

inline constexpr Property fixed[]{{"fixed", 1}};
inline constexpr Property carSettings[]{{"wheels", 2}, {"throttle", 1}};
inline constexpr Property frontSettings[]{{"connected", 72}, {"mountZ", -1}, {"steering", 1}};
inline constexpr Property rearSettings[]{{"connected", 72}, {"mountZ", 1}};
inline constexpr Property rigSettings[]{{"bones", 2}, {"iterations", 8}};
inline constexpr Property armSettings[]{{"root", 15}, {"connected", 15}, {"anchorX", -.5}, {"targetX", .5}};
inline constexpr Property handSettings[]{{"root", 15}, {"connected", 23}, {"anchorX", -.5}, {"targetX", .5}};
inline constexpr Property crateSettings[]{{"integrity", 75}, {"pieces", 2}};
inline constexpr Property partSettings[]{{"connected", 500}};

inline constexpr Component floor[]{{"RigidBody3D", fixed, 1}};
inline constexpr Component car[]{{"Vehicle3D", carSettings, 2}, {"RigidBody3D"}};
inline constexpr Component front[]{{"VehicleWheel3D", frontSettings, 3}};
inline constexpr Component rear[]{{"VehicleWheel3D", rearSettings, 2}};
inline constexpr Component torso[]{{"Ragdoll3D", rigSettings, 2}, {"RigidBody3D", fixed, 1}};
inline constexpr Component hand[]{{"RagdollBone3D", handSettings, 4}, {"RigidBody3D", fixed, 1}};
inline constexpr Component arm[]{{"RagdollBone3D", armSettings, 4}, {"RigidBody3D", fixed, 1}};
inline constexpr Component crate[]{{"Destructible3D", crateSettings, 2}};
inline constexpr Component fragment[]{{"FracturePiece3D", partSettings, 1}, {"RigidBody3D", fixed, 1}};

// The source IDs are independent of runtime handles and declaration order.
inline constexpr Placement objects[]{
    {.name="Road", .role=Role::Empty3D, .y=-50, .rectangle={5000,100}, .depth=5000,
     .components=floor, .componentCount=1},
    {.name="Chassis", .role=Role::Empty3D, .y=55, .rectangle={100,50}, .depth=200,
     .components=car, .componentCount=2},
    {.name="Front", .role=Role::Empty3D, .parent=1, .components=front, .componentCount=1},
    {.name="Rear", .role=Role::Empty3D, .parent=1, .components=rear, .componentCount=1},
    {.name="Torso", .role=Role::Empty3D, .x=400, .y=400, .rectangle={50,50}, .components=torso, .componentCount=2},
    {.name="Hand", .role=Role::Empty3D, .x=600, .y=400, .rectangle={50,50}, .parent=6,
     .components=hand, .componentCount=2},
    {.name="Arm", .role=Role::Empty3D, .x=500, .y=400, .rectangle={50,50}, .parent=4,
     .components=arm, .componentCount=2},
    {.name="Crate", .role=Role::Empty3D, .x=-500, .y=200, .components=crate, .componentCount=1},
    {.name="Left", .role=Role::Empty3D, .x=-100, .rectangle={80,80}, .parent=7,
     .components=fragment, .componentCount=2},
    {.name="Right", .role=Role::Empty3D, .x=100, .rectangle={80,80}, .parent=7,
     .components=fragment, .componentCount=2}
};
inline constexpr unsigned ids[]{99, 72, 87, 88, 15, 300, 23, 500, 310, 320};
inline constexpr Level levels[count]{{.name="Track", .objects=objects, .count=capacity, .sourceIds=ids}};
}
