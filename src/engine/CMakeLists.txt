set(sdk "${PROJECT_BINARY_DIR}/sdk/include/Alpha/Engine")
include("${PROJECT_SOURCE_DIR}/cmake/FixedGame.cmake")
alpha_fixed_headers("${sdk}")
configure_file("${PROJECT_SOURCE_DIR}/cmake/scripts/LightContract2D.slangh" "${sdk}/detail/LightContract2D.hpp" COPYONLY)
foreach(header IN ITEMS
        authoring/AssetImport.hpp
        authoring/Terrain.hpp
        authoring/TerrainBake.hpp
        authoring/TerrainScene.hpp
        authoring/SplineAsset.hpp
        authoring/SplineBake.hpp
        authoring/SceneAdditions.hpp
        authoring/SplineRails.hpp
        authoring/AudioMixerDocument.hpp
        authoring/WorldNavigation.hpp
        authoring/AssetInput.hpp
        authoring/ImageDecode.hpp
        authoring/AnimationHeader.hpp
        authoring/CharacterLodBake.hpp
        authoring/CharacterImpostor.hpp
        authoring/CharacterLodFields.hpp
        authoring/ComponentGroup.hpp
        authoring/WorldFiles.hpp
        authoring/WorldBuilder.hpp
        authoring/WorldScene.hpp
        authoring/SceneLighting.hpp
        authoring/SaveInspector.hpp
        authoring/AssetPaths.hpp
        authoring/NetworkTemplates.hpp
        authoring/AssetPlacement.hpp
        authoring/CanvasPreview.hpp
        authoring/DebugDraw.hpp
        authoring/DebugMapping.hpp
        authoring/DebugStream.hpp
        authoring/EcsDebug.hpp
        authoring/DialogueGraphData.hpp
        authoring/DialogueGraphLocales.hpp
        authoring/DialogueProfile.hpp
        authoring/EditorExtensions.hpp
        authoring/EditorLayoutSource.hpp
        authoring/JsonSource.hpp
        authoring/LevelFormat.hpp
        authoring/LuaTokens.hpp
        authoring/MeshPreview.hpp
        authoring/MeshTarget.hpp
        authoring/ModelImport.hpp
        authoring/AnimationPreview.hpp
        authoring/AnimationSource.hpp
        authoring/AnimationImport.hpp
        authoring/AnimationGLTF.hpp
        authoring/AnimationFBX.hpp
        authoring/ModelPlacement.hpp
        authoring/Origin.hpp
        authoring/PlaySession.hpp
        authoring/SimulationInfo.hpp
        authoring/SimulationArchive.hpp
        authoring/SimulationBinding.hpp
        authoring/SimulationTimeline.hpp
        authoring/PreviewModel.hpp
        authoring/PreviewTiles.hpp
        authoring/PropertyAccess.hpp
        authoring/SceneBuild.hpp
        authoring/SceneData.hpp
        authoring/SceneFiles.hpp
        authoring/SceneObject.hpp
        authoring/SceneComposition.hpp
        authoring/SceneProject.hpp
        authoring/ShaderGraph.hpp
        authoring/ShaderPrograms.hpp
        authoring/ShaderCompiler.hpp
        authoring/ShaderExpression.hpp
        authoring/ShaderGraphDocument.hpp
        authoring/ShaderSubgraphs.hpp
        authoring/ShaderFallback.hpp
        authoring/ShaderReflection.hpp
        authoring/SpriteData.hpp
        authoring/TileEdits.hpp
        authoring/SpriteFiles.hpp
        authoring/SpriteSlicer.hpp)
    cmake_path(GET header FILENAME name)
    configure_file("${header}" "${sdk}/Authoring/${name}" COPYONLY)
endforeach()
if(ALPHA_BUILD_RENDERER)
    configure_file("core/System.hpp" "${sdk}/System.hpp" COPYONLY)
    configure_file("core/ModalWindow.hpp" "${sdk}/ModalWindow.hpp" COPYONLY)
endif()
set(component_headers graphics/Animator.hpp graphics/SkinnedMeshRenderer.hpp graphics/Drawable.hpp ../contracts/Material.hpp graphics/MeshRenderer.hpp graphics/MeshLod.hpp graphics/MeshTint.hpp graphics/Camera3D.hpp graphics/Primitive3D.hpp
                      graphics/CharacterLod.hpp ../contracts/Rectangle.hpp graphics/UI.hpp)
foreach(header IN ITEMS
        core/Export.hpp
        core/detail/DesktopHost.hpp
        scene/detail/DesktopScene.hpp
        scene/detail/SceneArchive.hpp
        modules/detail/ModuleService.hpp
        core/HotReload.hpp
        core/FrameRecorder.hpp
        core/RemoteProfiler.hpp
        core/ModuleSettings.hpp
        core/detail/SettingsHints.hpp
        graphics/AnimationFile.hpp
        graphics/BakedLighting3D.hpp
        graphics/LightBaker3D.hpp
        graphics/StaticMeshLod.hpp
        graphics/ParticleFile.hpp
        graphics/UILayout.hpp
        graphics/FrameCapture.hpp
        graphics/WorldProfile.hpp
        graphics/LiveWidgets.hpp
        graphics/LiveScreen.hpp
        graphics/LivePanels.hpp
        graphics/detail/GpuLight2D.hpp
        graphics/detail/FramePixels.hpp
        graphics/detail/LightPasses2D.hpp
        graphics/detail/LightTexture2D.hpp
        graphics/detail/PackedFloat4Block.hpp
        graphics/detail/ShadowBlock2D.hpp
        graphics/detail/GpuSightFog2D.hpp
        graphics/detail/SightFogSectors.hpp
        graphics/detail/LightExposure2D.hpp
        modules/Module.hpp
        resources/detail/NativeResources.hpp
        resources/detail/AssetReflection.hpp
        resources/MaterialDocument.hpp
        scripting/detail/NativeCall.hpp
        resources/ResourceManager.hpp
        scene/detail/ComponentFields.hpp
        scripting/Bindings.hpp
        scripting/detail/NativeMetadata.hpp
        scripting/detail/NativeReflection.hpp
        scripting/detail/NativeValue.hpp
        scripting/detail/ScriptDiscovery.hpp
        scripting/detail/ScriptAccess.hpp
        serialization/detail/DocumentFormat.hpp
        serialization/detail/Subobject.hpp
        serialization/detail/Graph.hpp
        serialization/detail/ContainerSchema.hpp
        serialization/detail/BinarySchema.hpp
        serialization/detail/BinaryStream.hpp
        serialization/detail/Records.hpp
        serialization/Document.hpp
        serialization/Formats.hpp
        serialization/SaveFile.hpp
        serialization/VersionedSave.hpp
        serialization/Serialization.hpp
        threading/Jobs.hpp)
    string(REGEX REPLACE "^[^/]+/(.*)$" "\\1" name "${header}")
    configure_file("${header}" "${sdk}/${name}" COPYONLY)
endforeach()

if(NOT ALPHA_BUILD_UI)
    list(REMOVE_ITEM component_headers graphics/UI.hpp)
endif()
set(includes "")
foreach(header IN LISTS component_headers)
    cmake_path(GET header FILENAME name)
    if(header MATCHES "contracts/")
        string(APPEND includes "#include <Alpha/Contracts/${name}>\n")
    else()
        string(APPEND includes "#include <Alpha/Engine/${name}>\n")
    endif()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/BuiltinComponents.hpp" CONTENT "${includes}" @ONLY)
if(NOT ALPHA_NATIVE_REFLECTION AND NOT ALPHA_FLAG_REFLECTION)
    alpha_compat_components(${component_headers})
endif()

if(TARGET Alpha::Resolver)
    configure_file(resources/ResourceInjector.hpp "${sdk}/ResourceInjector.hpp" COPYONLY)
    add_library(AlphaResourceInjection INTERFACE)
    add_library(Alpha::Injection ALIAS AlphaResourceInjection)
    set_target_properties(AlphaResourceInjection PROPERTIES EXPORT_NAME Injection)
    target_link_libraries(AlphaResourceInjection INTERFACE Alpha::Engine Alpha::Resolver)
    install(TARGETS AlphaResourceInjection EXPORT AlphaEngineTargets)
endif()

if(ALPHA_STATIC_ENGINE)
    add_library(AlphaEngine STATIC)
    target_compile_definitions(AlphaSDK INTERFACE ALPHA_STATIC_ENGINE)
    if(MSVC)
        set(sections /Gy /Gw)
        set(discard /OPT:REF)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set(sections -ffunction-sections -fdata-sections)
        if(APPLE)
            set(discard LINKER:-dead_strip)
        else()
            set(discard LINKER:--gc-sections)
        endif()
    endif()
    # Retain optional code only if the final static consumer actually uses
    # it. Keep full symbols/section grouping for the debugging profiles.
    target_compile_options(AlphaSDK INTERFACE "$<$<CONFIG:Release,MinSizeRel>:${sections}>")
    target_link_options(AlphaEngine INTERFACE "$<$<CONFIG:Release,MinSizeRel>:${discard}>")
    foreach(archive IN ITEMS AlphaThreadManagement ResourceManagement AlphaJson AlphaResolver ufbx)
        if(TARGET ${archive})
            target_compile_options(${archive} PRIVATE "$<$<CONFIG:Release,MinSizeRel>:${sections}>")
        endif()
    endforeach()
else()
    add_library(AlphaEngine SHARED)
    # The core only writes Lua hints from a single translation unit. Keep that
    # small writer local to the shared library. Modules use the compiled SDK.
    set_property(TARGET AlphaEngine PROPERTY ALPHA_IO_HEADER_ONLY ON)
    target_compile_definitions(AlphaEngine PRIVATE ALPHA_ENGINE_BUILD)
endif()
target_sources(AlphaEngine PRIVATE
    core/Runtime.cpp
    core/ProcessMemory.cpp
    scene/MaterialCodec.cpp
    modules/ModuleService.cpp
    modules/ModuleRegistry.cpp
    modules/ModuleLoader.cpp
    modules/ModuleReloader.cpp
    modules/ModuleWatcher.cpp
    modules/ServiceRegistry.cpp
    core/Shared.cpp
    core/Settings.cpp
    graphics/WindowRegistry.cpp
    modules/Library.cpp
    resources/Assets.cpp
    scene/GameObject.cpp
    scene/ComponentEvents.cpp
    scene/Schedule.cpp
    scene/SceneSave.cpp
    scripting/Bindings.cpp
    scripting/BindingValidation.cpp
    scripting/Engine.cpp
    serialization/SaveFile.cpp
    threading/Jobs.cpp)
add_library(Alpha::Engine ALIAS AlphaEngine)
option(ALPHA_TRACE_JOBS "Enable opt-in profiler timings for synchronous job dispatches" ${ALPHA_BUILD_EDITOR})
set_property(SOURCE threading/Jobs.cpp APPEND PROPERTY COMPILE_DEFINITIONS "ALPHA_TRACE_JOBS=$<BOOL:${ALPHA_TRACE_JOBS}>")
target_include_directories(AlphaEngine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(AlphaEngine PRIVATE ALPHA_BUILTIN_UI=$<BOOL:${ALPHA_BUILD_UI}>)
if(ALPHA_DOCUMENT_FORMATS)
    target_sources(AlphaEngine PRIVATE core/SettingsSections.cpp serialization/Formats.cpp serialization/Cbor.cpp)
    if(ALPHA_BUILD_UI)
        target_compile_definitions(AlphaSDK INTERFACE "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:ALPHA_GAME_PACKED>>>:ALPHA_UI_DOCUMENTS=1>")
        target_sources(AlphaEngine PRIVATE graphics/UILayout.cpp graphics/Screen.cpp)
    endif()
endif()
if(WIN32)
    set_target_properties(AlphaEngine PROPERTIES PREFIX "")
endif()
if(ALPHA_MINGW_X64 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(runtime_dirs "${compiler_bin}")
    foreach(dir IN LISTS CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES)
        list(APPEND runtime_dirs "${dir}" "${dir}/../bin")
    endforeach()
    foreach(dll IN ITEMS libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
        unset(runtime_file)
        find_file(runtime_file "${dll}" PATHS ${runtime_dirs}
            NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE)
        if(runtime_file)
            add_custom_command(TARGET AlphaEngine POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${alpha_runtime_dir}"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${runtime_file}" "${alpha_runtime_dir}" VERBATIM)
            install(FILES "${runtime_file}" DESTINATION bin)
        endif()
    endforeach()
endif()
target_compile_definitions(AlphaEngine PRIVATE ALPHA_DYNAMIC_MODULES=$<BOOL:${ALPHA_DYNAMIC_MODULES}>)
target_link_libraries(AlphaEngine
    PUBLIC AlphaSDK Threads::Threads Alpha::ResourceManagement
    PRIVATE Alpha::ThreadManagement)
if(WIN32)
    target_link_libraries(AlphaEngine INTERFACE ws2_32)
elseif(CMAKE_DL_LIBS)
    target_link_libraries(AlphaEngine INTERFACE ${CMAKE_DL_LIBS})
endif()
if(ALPHA_DYNAMIC_MODULES)
    target_link_libraries(AlphaEngine PRIVATE ${CMAKE_DL_LIBS})
endif()
set_target_properties(AlphaEngine PROPERTIES
    INSTALL_RPATH "$ORIGIN" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)

alpha_module_api(AlphaEngine api CORE)

get_target_property(features AlphaSDK INTERFACE_COMPILE_FEATURES)
if(ALPHA_BUILD_LUA AND NOT "cxx_std_26" IN_LIST features)
    message(FATAL_ERROR "Lua native API discovery requires C++26 reflection. Use managed GCC 16.2.")
endif()
