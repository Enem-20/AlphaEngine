if(ALPHA_BUILD_VULKAN)
    add_subdirectory("${ALPHA_LOGGER_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/external/AlphaMetaLogger")
    alpha_system(AlphaMetaLogger MetaLogger LINKED)
endif()
add_subdirectory("${ALPHA_RENDERER_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/external/AlphaRenderer")

alpha_engine_module(AlphaRenderer RendererModule.cpp GraphicsPlan.cpp RenderGraph.cpp MaterialCatalog.cpp Meshes.cpp
    Primitives.cpp Materials.cpp)
target_link_libraries(AlphaRenderer PRIVATE Alpha::Json "$<BUILD_INTERFACE:AlphaRendererCore>" SDL3::SDL3 Threads::Threads)
if(ALPHA_BUILD_VULKAN)
    target_link_libraries(AlphaRenderer PRIVATE "$<INSTALL_INTERFACE:Alpha::MetaLogger;Alpha::ResolverCore>")
endif()
