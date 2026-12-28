#include "MeshPbr.hpp"

namespace Alpha::Engine::Render::pbr {

ProgramPtr makeProgram(std::uint64_t version) {
    static constexpr unsigned char source[] = {
#embed "MeshPbr.glsl"
        , 0
    };
    auto program = std::make_shared<ShaderProgram>();
    program->path = "AlphaEngine/MeshPbr";
    program->version = version;
    program->glsl = reinterpret_cast<const char*>(source);
#if ALPHA_HAS_VULKAN
    static constexpr std::uint32_t shader[] =
#include "pbr.frag.inc"
    ;
    program->spirv.assign(std::begin(shader),std::end(shader));
#endif
    program->extended = true;
    program->wordCount = program->uniformWords = words;
    program->samplerCount = 2;
    program->fields = {
        {"params", ShaderKind::Vec4, 0, words/4, 4},
        {"depthAtlas", ShaderKind::Sampler, 0},
        {"skyCube", ShaderKind::Sampler, 1}
    };
    return program;
}
}
