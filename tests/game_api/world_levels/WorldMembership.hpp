#pragma once
#define ALPHA_WORLD_OBJECTS 1
#include <Alpha/Engine/SceneWorld.hpp>
namespace Gameplay::Worlds {
// Exercise the level template with a map outside the loaded range. No
// camera visits this region, so the test needs no region payload.
inline constexpr bool streamAssets = false;
inline constexpr Alpha::Engine::WorldRegion regions[]{{"materials/glider.mat", {100,0,0}, 5, 5}};
inline constexpr unsigned offsets[]{0,0};
inline constexpr Alpha::Engine::WorldDefinition catalog[]{
    {"Port",regions,{},offsets,{},8,65536,true}
};
inline std::span<const unsigned> members(const char*) { return {}; }
}
