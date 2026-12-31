#pragma once

#include "Shader.hpp"
#include <cmath>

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

// Only the generated shader opts in. A custom vertex program can use the same
// user-facing "joints" and "weights" channels without changing its lighting.
inline unsigned skinJoints(const ShaderProgram& shader) {
    if (shader.attributes.size()!=2 || shader.fields.size()!=1 || shader.vertex.spirv.empty() ||
        !shader.geometry.spirv.empty() || !shader.hull.spirv.empty() || !shader.domain.spirv.empty() ||
        shader.samplerCount || shader.attributes[0].name!="alphaSkinJoints" ||
        shader.attributes[0].components!=4 || shader.attributes[1].name!="weights" ||
        shader.attributes[1].components!=4) return 0;
    const auto& rows=shader.fields.front();
    if (rows.name!="skinRows" || rows.kind!=ShaderKind::Vec4 || rows.index || rows.rows!=1 ||
        rows.stride!=4 || rows.count%3 || rows.count>3*256 || shader.wordCount!=rows.count*4)
        return 0;
    return unsigned(rows.count/3);
}

inline bool skinFits(const ShaderLimits& limits, std::size_t paletteWords) {
    return paletteWords<=limits.vertexWords && limits.words>=words && paletteWords<=limits.words-words;
}

// Check all four indices, including zero-weight lanes. The GPU fetches them
// unconditionally. Validation runs only when publishing a new attribute stream.
inline bool validSkin(std::span<const float> data, unsigned joints) {
    if (!joints || joints>256 || data.empty() || data.size()%8) return false;
    for (std::size_t i=0;i<data.size();i+=8) {
        float sum{};
        for (unsigned j=0;j<4;++j) {
            const auto id=data[i+j], weight=data[i+4+j];
            if (!(id>=0 && id<joints && id==std::floor(id) && weight>=0)) return false;
            sum+=weight;
        }
        if (!(std::abs(sum-1)<.0001f)) return false;
    }
    return true;
}

ProgramPtr makeProgram(std::uint64_t version, bool clustered=false, bool cutout=false, bool baked=false,
                       unsigned joints=0);

}
