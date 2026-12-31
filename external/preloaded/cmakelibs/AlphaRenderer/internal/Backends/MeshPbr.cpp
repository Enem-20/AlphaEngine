#include "MeshPbr.hpp"

namespace Alpha::Engine::Render::pbr {

ProgramPtr makeProgram(std::uint64_t version, bool clustered, bool cutout, bool baked, unsigned joints) {
    if (joints>256) return {};
    static constexpr unsigned char source[] = {
#embed "MeshPbr.glsl"
        , 0
    };
    auto program = std::make_shared<ShaderProgram>();
    program->path = clustered ? "AlphaEngine/ClusteredPbr" : "AlphaEngine/MeshPbr";
    program->version = version;
    if (clustered) program->glsl = "#define ALPHA_CLUSTERED 1\n";
    if (cutout) {
        program->path += "Cutout";
        program->glsl += "#define ALPHA_CUTOUT 1\n";
    }
    if (baked) {
        program->path += "Baked";
        program->glsl += "#define ALPHA_BAKED 1\n";
    }
    program->glsl += reinterpret_cast<const char*>(source);
#if ALPHA_HAS_VULKAN
    static constexpr std::uint32_t shader[] =
#include "pbr.frag.inc"
    ;
    static constexpr std::uint32_t gridShader[] =
#include "pbr_cluster.frag.inc"
    ;
    static constexpr std::uint32_t cutoutShader[] =
#include "pbr_cutout.frag.inc"
    ;
    static constexpr std::uint32_t gridCutoutShader[] =
#include "pbr_cluster_cutout.frag.inc"
    ;
    static constexpr std::uint32_t bakedShader[] =
#include "pbr_baked.frag.inc"
    ;
    static constexpr std::uint32_t gridBakedShader[] =
#include "pbr_cluster_baked.frag.inc"
    ;
    static constexpr std::uint32_t cutoutBakedShader[] =
#include "pbr_cutout_baked.frag.inc"
    ;
    static constexpr std::uint32_t gridCutoutBakedShader[] =
#include "pbr_cluster_cutout_baked.frag.inc"
    ;
    static constexpr std::span<const std::uint32_t> variants[2][2][2]{
        {{shader,gridShader},{cutoutShader,gridCutoutShader}},
        {{bakedShader,gridBakedShader},{cutoutBakedShader,gridCutoutBakedShader}}
    };
    const auto code=variants[baked][cutout][clustered];
    program->spirv.assign(code.begin(),code.end());
    if (joints) {
        static constexpr std::uint32_t vertex[] =
#include "mesh_skin.vert.inc"
        ;
        program->vertex.spirv.assign(std::begin(vertex),std::end(vertex));
    }
#endif
    program->extended = true;
    program->lighting = true;
    program->wordCount = program->uniformWords = words;
    program->samplerCount = clustered ? 3 : 2;
    program->fields = {
        {"params", ShaderKind::Vec4, 0, words/4, 4},
        {"depthAtlas", ShaderKind::Sampler, 0},
        {"skyCube", ShaderKind::Sampler, 1}
    };
    if (clustered) program->fields.push_back({"lightGrid", ShaderKind::Sampler, 2});
    if (baked) program->fields.push_back({"lightAtlas", ShaderKind::Sampler, program->samplerCount++});
    if (joints) {
        program->path+="Skin"+std::to_string(joints);
        program->attributes={{"alphaSkinJoints",3,4},{"weights",4,4}};
        program->fields.push_back({"skinRows",ShaderKind::Vec4,words,3*joints,4});
        program->wordCount=program->uniformWords=words+12*joints;
    }
    return program;
}
}
