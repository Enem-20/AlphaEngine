install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME AlphaEngine.txt)
set(headers "${PROJECT_BINARY_DIR}/sdk/include")
include("${PROJECT_SOURCE_DIR}/cmake/FixedGame.cmake")
alpha_fixed_headers("${headers}/Alpha/Engine")

add_library(AlphaSDK INTERFACE)
set_property(TARGET AlphaSDK APPEND PROPERTY EXPORT_PROPERTIES ALPHA_SYSTEMS)
target_link_libraries(AlphaSDK INTERFACE Alpha::Contracts)
add_library(Alpha::SDK ALIAS AlphaSDK)
if(ALPHA_PS1_CXX26)
    target_compile_features(AlphaSDK INTERFACE cxx_std_26)
else()
    target_compile_features(AlphaSDK INTERFACE cxx_std_20)
endif()
target_compile_definitions(AlphaSDK INTERFACE ALPHA_PS1=1 ALPHA_EMBEDDED=1 ALPHA_STATIC_ENGINE=1 ALPHA_DISABLE_HOT_RELOAD=1)
target_include_directories(AlphaSDK INTERFACE "$<BUILD_INTERFACE:${headers}>" "$<INSTALL_INTERFACE:include>")
if(ALPHA_PS1_COMPACT)
    target_compile_options(AlphaSDK INTERFACE
        "$<BUILD_INTERFACE:$<$<AND:$<NOT:$<CONFIG:Debug>>,$<STREQUAL:$<TARGET_PROPERTY:TYPE>,STATIC_LIBRARY>>:-Os>>")
endif()
option(ALPHA_BUILD_LUA "Build Lua game scripts" ON)
if(ALPHA_BUILD_LUA)
    add_subdirectory("${PROJECT_SOURCE_DIR}/src/modules/lua/portable" "${PROJECT_BINARY_DIR}/src/modules/lua")
endif()

set(ps1_renderer "${PROJECT_SOURCE_DIR}/external/preloaded/cmakelibs/AlphaRenderer/internal/Backends/ps1")
add_subdirectory("${ps1_renderer}" "${PROJECT_BINARY_DIR}/external/AlphaRenderer")
psn00bsdk_add_library(AlphaAudio STATIC Audio.cpp)
psn00bsdk_add_library(AlphaEngine STATIC PlayStation.cpp GameArenas.cpp Shared.cpp Settings.cpp GameWindows.cpp GameSlot.cpp GameAssets.cpp)
target_include_directories(AlphaEngine PRIVATE "${ps1_renderer}")
if(ALPHA_PS1_CXX26 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(libm "${PROJECT_SOURCE_DIR}/external/submodules/cmakelibs/SDL3/src/libm")
    target_sources(AlphaEngine PRIVATE Filesystem.cpp Streams.cpp Standard.cpp)
    foreach(unit IN ITEMS e_atan2 s_atan e_fmod e_rem_pio2 e_sqrt k_cos k_rem_pio2 k_sin s_copysign s_cos s_fabs s_floor s_scalbn s_sin)
        target_sources(AlphaEngine PRIVATE "${libm}/${unit}.c")
    endforeach()
    target_include_directories(AlphaEngine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/libm" "${libm}")
    install(FILES "${libm}/../../LICENSE.txt" DESTINATION licenses RENAME SDL3.txt)
    install(FILES libm/LICENSE.txt DESTINATION licenses RENAME fdlibm.txt)
endif()
foreach(module IN ITEMS Engine Renderer Audio)
    alpha_system(Alpha${module} ${module} LINKED)
    set_target_properties(Alpha${module} PROPERTIES PSN00BSDK_TARGET_TYPE EXECUTABLE_GPREL)
    if(module STREQUAL "Renderer")
        target_link_libraries(AlphaRenderer PUBLIC Alpha::Contracts)
    else()
        target_link_libraries(Alpha${module} PUBLIC AlphaSDK)
    endif()
endforeach()
if(BUILD_TESTING AND ALPHA_PS1_CXX26 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    psn00bsdk_add_library(AlphaReflectionTest OBJECT
        "${PROJECT_SOURCE_DIR}/tests/ps1_reflection.cpp"
        "${PROJECT_SOURCE_DIR}/tests/ps1_physics.cpp"
        "${PROJECT_SOURCE_DIR}/tests/fixed_graph.cpp"
        "${PROJECT_SOURCE_DIR}/tests/ps1_filesystem.cpp"
        "${PROJECT_SOURCE_DIR}/tests/ps1_streams.cpp"
        "${PROJECT_SOURCE_DIR}/tests/ps1_card_stream.cpp")
    set_target_properties(AlphaReflectionTest PROPERTIES PSN00BSDK_TARGET_TYPE EXECUTABLE_GPREL)
    target_link_libraries(AlphaReflectionTest PRIVATE AlphaSDK)
endif()
target_link_libraries(AlphaEngine PUBLIC AlphaRenderer AlphaAudio)
target_link_libraries(AlphaEngine PUBLIC ${PSN00BSDK_LIBRARIES} gcc)

set(package lib/cmake/AlphaEngine)
include("${PROJECT_SOURCE_DIR}/cmake/WidgetSchema.cmake")
set(cmake "${PROJECT_SOURCE_DIR}/cmake")
include("${cmake}/PackTool.cmake")
alpha_install_packer("${package}")
include("${cmake}/SDKManifest.cmake")
alpha_write_sdk_manifest("${package}")
set_target_properties(AlphaSDK PROPERTIES EXPORT_NAME SDK)
install(TARGETS AlphaSDK EXPORT AlphaEngineTargets)
install(EXPORT AlphaEngineTargets NAMESPACE Alpha:: DESTINATION ${package})
install(DIRECTORY "${headers}/" DESTINATION include)
install(FILES "${cmake}/WorldPreflight.cmake"
    "${cmake}/PlayStation.cmake" "${cmake}/PlayStation.xml" "${cmake}/PlatformAssets.cmake" "${cmake}/FixedGame.cmake" "${cmake}/PanelLayout.cmake" "${cmake}/StyleSheet.cmake" "${cmake}/CompileCanvas.cmake" "${cmake}/Canvas.hpp.in" "${cmake}/CanvasSyntax.cmake" "${cmake}/EditorCanvas.hpp.in" "${cmake}/ui.cmake" "${cmake}/EditorCanvas.cmake" "${cmake}/EditorCanvas.lua" "${cmake}/Canvas.lua" "${cmake}/SceneScripts.cmake" "${cmake}/GameLimits.cmake"
    "${cmake}/PlayStationGCC.cmake" "${cmake}/PlayStationSDK.cmake" "${cmake}/PlayStationClang.cmake"
    "${cmake}/GNUStandard.cmake"
    DESTINATION ${package})
install(DIRECTORY "${cmake}/toolchains" "${cmake}/host-tools" "${cmake}/platforms" DESTINATION ${package}
    FILES_MATCHING PATTERN "*.cmake" PATTERN "*.cpp" PATTERN "*.inc" PATTERN "*.h" PATTERN "LICENSE*" PATTERN "*.json" PATTERN "*.patch"
    PATTERN "__pycache__" EXCLUDE)
install(FILES "${cmake}/scripts/ScriptFile.cpp.in"
    "${cmake}/scripts/WindowsMSYS.cmake" "${cmake}/scripts/BuildPlayStationGCC.cmake" "${cmake}/scripts/BuildPlayStationStdlib.cmake"
    "${cmake}/scripts/PlayStationContainers.cmake" "${cmake}/scripts/PlayStationText.cmake"
    "${cmake}/scripts/PlayStationPrepare.cmake" "${cmake}/scripts/PlayStation16.patch"
    "${cmake}/scripts/PlayStationStreams.hpp.in"
    "${cmake}/scripts/PlayStationFilesystem.hpp.in"
    "${cmake}/scripts/PlayStationMeta.cmake" "${cmake}/scripts/PlayStationCompiler.cmake" "${PROJECT_SOURCE_DIR}/tests/ps1_image.cmake"
    "${cmake}/scripts/PlayStationMemory.cmake"
    DESTINATION ${package}/scripts)
install(FILES "${cmake}/scripts/game/SyncAssets.cmake" DESTINATION ${package}/scripts/game)
install(FILES "${cmake}/project/starter/BuildGame.cmake" "${cmake}/project/starter/SceneSystems.cmake"
    "${cmake}/project/starter/AssetPipeline.cmake"
        "${cmake}/project/starter/PlatformProfiles.cmake" "${cmake}/project/starter/PlatformCatalog.json"
        "${cmake}/project/starter/StarterGame.hpp" "${cmake}/project/starter/Hud.cpp" DESTINATION ${package}/project/starter)
install(DIRECTORY "${cmake}/project/levels/cmake" DESTINATION ${package}/project/levels)
install(FILES ../Entry.cpp DESTINATION ${package}/platform)
install(DIRECTORY stdlib DESTINATION ${package}/platform)
if(ALPHA_BUILD_LUA)
    install(FILES "${PROJECT_BINARY_DIR}/bin/Lua-LICENSE.txt" DESTINATION licenses)
endif()
install(FILES "${ALPHA_PS1_ROOT}/share/psn00bsdk/doc/LICENSE.md" DESTINATION licenses RENAME PSn00bSDK.md OPTIONAL)
configure_file("${cmake}/PlayStationConfig.cmake.in" "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake" DESTINATION ${package})
if(ALPHA_PS1_GXX AND NOT ALPHA_SDK_TARGET_ID)
    configure_file("${cmake}/PlayStationEditor.cmake.in" "${PROJECT_BINARY_DIR}/EditorTarget.cmake" @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/EditorTarget.cmake" DESTINATION ${package})
endif()
if(ALPHA_PS1_GXX)
    file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/ps1-tools.txt" CONTENT
        "@ALPHA_PS1_ROOT@
@ALPHA_PS1_GXX@
@ALPHA_PS1_STDLIB@
" @ONLY)
endif()


install(FILES
    "${cmake}/Optimization.cmake"
    "${cmake}/PlayStationOptimization.cmake"
    DESTINATION ${package})
