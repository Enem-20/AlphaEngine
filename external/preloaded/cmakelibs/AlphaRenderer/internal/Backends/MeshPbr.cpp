#include "MeshPbr.hpp"

namespace Alpha::Engine::Render::pbr {

ProgramPtr makeProgram(std::uint64_t version, bool clustered) {
    static constexpr unsigned char source[] = {
#embed "MeshPbr.glsl"
        , 0
    };
    auto program = std::make_shared<ShaderProgram>();
    program->path = clustered ? "AlphaEngine/ClusteredPbr" : "AlphaEngine/MeshPbr";
    program->version = version;
    if (clustered) program->glsl = "#define ALPHA_CLUSTERED 1\n";
    program->glsl += reinterpret_cast<const char*>(source);
#if ALPHA_HAS_VULKAN
    static constexpr std::uint32_t shader[] =
#include "pbr.frag.inc"
    ;
    static constexpr std::uint32_t gridShader[] =
#include "pbr_cluster.frag.inc"
    ;
    auto code = clustered ? std::span<const std::uint32_t>(gridShader) : std::span<const std::uint32_t>(shader);
    program->spirv.assign(code.begin(),code.end());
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
    return program;
}
}
