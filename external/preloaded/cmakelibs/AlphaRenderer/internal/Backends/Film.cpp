#include "Film.hpp"

namespace Alpha::Engine::Render {
ProgramPtr filmProgram(FilmStage stage, std::uint64_t version) {
    static constexpr unsigned char source[] = {
#embed "Film.glsl"
        , 0
    };
    static constexpr const char* names[]{"DEPTH","AMBIENT","THRESHOLD","BLUR","RESOLVE","COMBINE","REFLECT","GRADE"};
    static_assert(std::size(names)==std::size_t(FilmStage::Count));
    const auto index=std::size_t(stage);
    if(index>=std::size(names)) return {};
    auto program=std::make_shared<ShaderProgram>();
    program->version=version;
    program->path=std::string("AlphaEngine/Film/")+names[index];
    program->glsl=std::string("#define ALPHA_")+names[index]+"\n"+reinterpret_cast<const char*>(source);
    if(stage==FilmStage::Ambient || stage==FilmStage::Combine || stage==FilmStage::Reflect) {
        program->samplerCount=1;
        program->fields.push_back({"auxiliary",ShaderKind::Sampler,0});
    }
#if ALPHA_HAS_VULKAN
    static constexpr std::uint32_t depthCode[] =
#include "DEPTH.frag.inc"
    ;
    static constexpr std::uint32_t ambientCode[] =
#include "AMBIENT.frag.inc"
    ;
    static constexpr std::uint32_t thresholdCode[] =
#include "THRESHOLD.frag.inc"
    ;
    static constexpr std::uint32_t blurCode[] =
#include "BLUR.frag.inc"
    ;
    static constexpr std::uint32_t resolveCode[] =
#include "RESOLVE.frag.inc"
    ;
    static constexpr std::uint32_t combineCode[] =
#include "COMBINE.frag.inc"
    ;
    static constexpr std::uint32_t reflectCode[] =
#include "REFLECT.frag.inc"
    ;
    static constexpr std::uint32_t gradeCode[] =
#include "GRADE.frag.inc"
    ;
    static constexpr std::span<const std::uint32_t> shaders[]{depthCode, ambientCode, thresholdCode, blurCode,
        resolveCode, combineCode, reflectCode, gradeCode};
    static_assert(std::size(shaders)==std::size_t(FilmStage::Count));
    program->spirv.assign(shaders[index].begin(),shaders[index].end());
#endif
    return program;
}
}
