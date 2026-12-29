#pragma once

#include "Shader.hpp"

namespace Alpha::Engine::Render::pbr {

// Shared CPU/GL/Vulkan layout. Each entry is one std140 vec4, even for GLSL 330.
using Row = std::array<float,4>;
using LightRecord = std::array<Row,5>;
struct Parameters {
    Row positionRoughness;
    Row axesScale[3];
    Row eyeMetallic;
    Row finish;
    Row baked[6];
    Row counts;
    Row shadowGrid;
    Row probes[2][3];
    LightRecord lights[8];
};
static_assert(sizeof(Parameters)==60*sizeof(Row));
inline constexpr std::size_t words = sizeof(Parameters)/sizeof(float);
inline constexpr unsigned inlineLights = 8, maxProbes = 2, maxShadowTiles = 16;

ProgramPtr makeProgram(std::uint64_t version, bool clustered=false);

}
