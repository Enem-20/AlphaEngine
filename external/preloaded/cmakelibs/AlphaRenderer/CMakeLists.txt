set(backends "${CMAKE_CURRENT_SOURCE_DIR}/internal/Backends")
add_library(AlphaRendererCore OBJECT
    internal/Backends/DesktopRenderer.cpp
    internal/Backends/Shader.cpp
    internal/Backends/MeshPbr.cpp
    internal/Backends/Film.cpp
    internal/Backends/WindowSet.cpp
    internal/Backends/opengl/OpenGL.cpp)
target_include_directories(AlphaRendererCore PUBLIC "${backends}")
target_link_libraries(AlphaRendererCore PRIVATE Alpha::Contracts PUBLIC SDL3::SDL3 Threads::Threads)
set_target_properties(AlphaRendererCore PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
target_compile_options(AlphaRendererCore PRIVATE $<$<CXX_COMPILER_ID:GNU>:-fno-gnu-unique>)
if(NOT ALPHA_BUILD_VULKAN)
    return()
endif()

set(src "${ALPHA_RENDERER_SOURCE_DIR}/internal")
set(log "${ALPHA_LOGGER_SOURCE_DIR}/internal")
if(NOT EXISTS "${src}/Vulkan/VulkanResourceLoader.cpp" OR NOT EXISTS "${log}/Chronicler.cpp")
    message(FATAL_ERROR
        "Set ALPHA_RENDERER_SOURCE_DIR and ALPHA_LOGGER_SOURCE_DIR to the AlphaRenderer "
        "and AlphaMetaLogger source directories, or use -DALPHA_BUILD_VULKAN=OFF for OpenGL only.")
endif()

if(NOT ALPHA_DOCUMENT_FORMATS)
    message(FATAL_ERROR
        "AlphaRenderer requires C++26 reflection (-freflection, e.g. GCC 16). "
        "Use -DALPHA_BUILD_VULKAN=OFF for OpenGL only.")
endif()

if(NOT TARGET Vulkan::Headers AND EXISTS "${ALPHA_VULKAN_HEADERS_DIR}/CMakeLists.txt")
    set(VULKAN_HEADERS_ENABLE_MODULE OFF)
    add_subdirectory("${ALPHA_VULKAN_HEADERS_DIR}" "${PROJECT_BINARY_DIR}/external/Vulkan-Headers" EXCLUDE_FROM_ALL)
endif()
if(TARGET Vulkan::Headers)
    find_program(Vulkan_GLSLC_EXECUTABLE glslc HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin"
        NO_CMAKE_FIND_ROOT_PATH REQUIRED)
else()
    find_package(Vulkan REQUIRED COMPONENTS glslc)
endif()
set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/vulkan/shaders")
file(MAKE_DIRECTORY "${shader_dir}")
function(alpha_vulkan_shader shader output)
    set(source "${backends}/vulkan/shaders/${shader}")
    set(inputs "${source}")
    set(environment vulkan1.0)
    if("-DALPHA_INDEXED_TEXTURES=1" IN_LIST ARGN)
        set(environment vulkan1.2)
        list(APPEND inputs "${backends}/vulkan/IndexedCapacity.hpp")
    endif()
    if(shader STREQUAL "film.frag")
        list(APPEND inputs "${backends}/Film.glsl")
    endif()
    if(shader STREQUAL "visibility.comp")
        list(APPEND inputs "${backends}/VisibilityGrid.hpp" "${backends}/vulkan/shaders/VisibilityDepth.glsl")
    endif()
    if(shader STREQUAL "forward_plus.comp")
        list(APPEND inputs "${backends}/vulkan/ForwardPlusTiles.hpp")
    endif()
    if(shader STREQUAL "mesh.vert")
        list(APPEND inputs "${backends}/MeshIrradiance.glsl")
    elseif(shader STREQUAL "pbr.frag")
        list(APPEND inputs "${backends}/MeshPbr.glsl")
    endif()
    if(output MATCHES "_skin")
        list(APPEND inputs "${backends}/MeshSkin.glsl")
    endif()
    add_custom_command(OUTPUT "${shader_dir}/${output}.inc"
        COMMAND "${Vulkan_GLSLC_EXECUTABLE}" "--target-env=${environment}" -mfmt=c ${ARGN}
                "${source}" -o "${shader_dir}/${output}.inc"
        DEPENDS ${inputs} VERBATIM)
    target_sources(AlphaRendererCore PRIVATE "${shader_dir}/${output}.inc")
endfunction()
foreach(shader IN ITEMS quad.vert quad.frag mesh.vert pbr.frag)
    alpha_vulkan_shader("${shader}" "${shader}")
endforeach()
alpha_vulkan_shader(pbr.frag pbr_cluster.frag "-DALPHA_CLUSTERED=1")
alpha_vulkan_shader(pbr.frag pbr_cutout.frag -DALPHA_CUTOUT=1)
alpha_vulkan_shader(pbr.frag pbr_cluster_cutout.frag -DALPHA_CLUSTERED=1 -DALPHA_CUTOUT=1)
alpha_vulkan_shader(pbr.frag pbr_baked.frag -DALPHA_BAKED=1)
alpha_vulkan_shader(pbr.frag pbr_cluster_baked.frag -DALPHA_CLUSTERED=1 -DALPHA_BAKED=1)
alpha_vulkan_shader(pbr.frag pbr_cutout_baked.frag -DALPHA_CUTOUT=1 -DALPHA_BAKED=1)
alpha_vulkan_shader(pbr.frag pbr_cluster_cutout_baked.frag -DALPHA_CLUSTERED=1 -DALPHA_CUTOUT=1 -DALPHA_BAKED=1)
foreach(effect IN ITEMS DEPTH AMBIENT THRESHOLD BLUR RESOLVE COMBINE REFLECT GRADE)
    alpha_vulkan_shader(film.frag "${effect}.frag" "-DALPHA_${effect}=1")
endforeach()
alpha_vulkan_shader(quad.vert sprite.vert -DALPHA_SPRITE_INSTANCES=1)
alpha_vulkan_shader(mesh.vert instances.vert -DALPHA_MESH_INSTANCES=1)
alpha_vulkan_shader(mesh.vert mesh_skin.vert -DALPHA_VULKAN_SKIN=1)
alpha_vulkan_shader(quad.frag instances.frag -DALPHA_MESH_INSTANCES=1)
alpha_vulkan_shader(quad.vert indexed_sprite.vert -DALPHA_SPRITE_INSTANCES=1 -DALPHA_INDEXED_TEXTURES=1)
alpha_vulkan_shader(quad.frag indexed_sprite.frag -DALPHA_INDEXED_TEXTURES=1)
alpha_vulkan_shader(mesh.vert indexed_instances.vert -DALPHA_MESH_INSTANCES=1 -DALPHA_INDEXED_TEXTURES=1)
alpha_vulkan_shader(quad.frag indexed_instances.frag -DALPHA_MESH_INSTANCES=1 -DALPHA_INDEXED_TEXTURES=1)
alpha_vulkan_shader(visibility.comp visibility.comp)
alpha_vulkan_shader(forward_plus.comp forward_plus.comp)
alpha_vulkan_shader(particles.comp particles.comp)
alpha_vulkan_shader(temporal.comp temporal.comp)
# Standalone Vulkan effects are opt-in and use the consumer's Vulkan loader.
# The precompiled kernels keep glslc out of the installed SDK requirements.
install(FILES
    internal/Backends/vulkan/Compute.hpp internal/Backends/vulkan/Compute.inl
    internal/Backends/vulkan/VulkanCheck.hpp internal/Backends/vulkan/MappedBuffer.hpp
    internal/Backends/vulkan/ForwardPlus.hpp internal/Backends/vulkan/ForwardPlusTiles.hpp
    internal/Backends/vulkan/GpuParticles.hpp internal/Backends/vulkan/TemporalResolve.hpp
    "${shader_dir}/forward_plus.comp.inc" "${shader_dir}/particles.comp.inc"
    "${shader_dir}/temporal.comp.inc"
    DESTINATION include/Alpha/Renderer/Vulkan)
install(DIRECTORY examples/VulkanCompute DESTINATION examples)
alpha_vulkan_shader(shadow.vert shadow.vert)
alpha_vulkan_shader(shadow.frag shadow.frag)
alpha_vulkan_shader(shadow.vert shadow_cutout.vert -DALPHA_CUTOUT=1)
alpha_vulkan_shader(shadow.vert shadow_skin.vert -DALPHA_VULKAN_SKIN=1)
alpha_vulkan_shader(shadow.vert shadow_skin_cutout.vert -DALPHA_VULKAN_SKIN=1 -DALPHA_CUTOUT=1)
alpha_vulkan_shader(shadow.frag shadow_cutout.frag -DALPHA_CUTOUT=1)


target_sources(AlphaRendererCore PRIVATE
    "${src}/ErrorHandling/ErrorCtx.cpp"
    "${src}/Vulkan/VulkanExtensionBuilder.cpp"
    "${src}/Vulkan/VulkanResourceLoader.cpp"
    internal/Backends/vulkan/VulkanBackend.cpp
    internal/Backends/vulkan/VulkanFrames.cpp
    internal/Backends/vulkan/Visibility.cpp
    internal/Backends/vulkan/Textures.cpp
    internal/Backends/vulkan/ShadowCache.cpp
    internal/Backends/vulkan/Pipeline.cpp
    internal/Backends/vulkan/PostProcess.cpp
    internal/Backends/vulkan/GraphTargets.cpp
    internal/Backends/vulkan/Compute.cpp
    internal/Backends/vulkan/Presentation.cpp
    internal/Backends/RendererLogger.cpp)
target_include_directories(AlphaRendererCore PRIVATE "${src}" "${shader_dir}")
target_link_libraries(AlphaRendererCore PUBLIC AlphaMetaLogger Vulkan::Headers Alpha::ResolverCore)
target_compile_options(AlphaRendererCore PRIVATE -include "${backends}/vulkan/VulkanCalls.hpp")
target_compile_definitions(AlphaRendererCore PUBLIC ALPHA_HAS_VULKAN=1)
target_compile_definitions(AlphaRendererCore PRIVATE
    ALPHA_RENDERER_VERSION_MAJOR=0 ALPHA_RENDERER_VERSION_MINOR=0 ALPHA_RENDERER_VERSION_PATCH=1
    ENGINE_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    ENGINE_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    ENGINE_VERSION_PATCH=${PROJECT_VERSION_PATCH})
