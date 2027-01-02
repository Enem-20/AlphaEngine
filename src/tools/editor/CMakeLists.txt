cmake_minimum_required(VERSION 3.28)
project(AlphaEditor LANGUAGES C CXX)
if(PROJECT_IS_TOP_LEVEL)
    find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Authoring)
endif()
set(editor_sources "${CMAKE_CURRENT_LIST_DIR}")
alpha_add_game(AlphaEditor CUSTOM_ENTRY MAIN "${editor_sources}/Main.cpp"
    ASSETS "${editor_sources}/terminal/assets")
if(NOT TARGET AlphaRetroProfile AND EXISTS "${editor_sources}/../retro/CMakeLists.txt")
    add_subdirectory(../retro "${CMAKE_CURRENT_BINARY_DIR}/retro-profile")
endif()
if(TARGET AlphaRetroProfile)
    add_dependencies(AlphaEditor AlphaRetroProfile)
elseif(EXISTS "${AlphaEngine_RUNTIME_DIR}/AlphaRetroProfile${CMAKE_EXECUTABLE_SUFFIX}")
    install(PROGRAMS "${AlphaEngine_RUNTIME_DIR}/AlphaRetroProfile${CMAKE_EXECUTABLE_SUFFIX}" DESTINATION bin)
endif()
if(TARGET AlphaServer)
    add_dependencies(AlphaEditor AlphaServer)
elseif(EXISTS "${AlphaEngine_RUNTIME_DIR}/AlphaServer${CMAKE_EXECUTABLE_SUFFIX}")
    add_custom_command(TARGET AlphaEditor POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${AlphaEngine_RUNTIME_DIR}/AlphaServer${CMAKE_EXECUTABLE_SUFFIX}" "$<TARGET_FILE_DIR:AlphaEditor>")
endif()
set(editor_system_includes "")
foreach(directory IN LISTS CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
    if(IS_ABSOLUTE "${directory}" AND IS_DIRECTORY "${directory}")
        file(REAL_PATH "${directory}" directory)
        string(APPEND editor_system_includes "${directory}\n")
    endif()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/AlphaEditorSystemIncludes.hpp" CONTENT [=[#pragma once
#include <string_view>
namespace Editor {
inline constexpr std::string_view editorSystemIncludes = R"dirs(@editor_system_includes@)dirs";
}
]=] @ONLY)
target_include_directories(AlphaEditor BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(COMMAND alpha_desktop_parallel_lto)
    alpha_desktop_parallel_lto(AlphaEditor)
endif()
include(panels/Profiler.cmake)
alpha_profile_allocations(AlphaEditor)
include(regex/Build.cmake)
alpha_editor_regex(AlphaEditor)
set(vterm "${editor_sources}/terminal/libvterm")
file(GLOB vterm_sources "${vterm}/src/*.c")
target_sources(AlphaEditor PRIVATE
    "${editor_sources}/project/ProjectLauncher.cpp"
    "${editor_sources}/vcs/WorkspaceFiles.cpp"
    "${editor_sources}/vcs/RevisionJob.cpp"
    "${editor_sources}/vcs/VersionStudio.cpp"
    "${editor_sources}/vcs/LocalChanges.cpp"
    "${editor_sources}/vcs/Repository.cpp"
    "${editor_sources}/vcs/ModelDiff.cpp"
    "${editor_sources}/vcs/ImageDiff.cpp"
    "${editor_sources}/vcs/TextDiff.cpp"
    "${editor_sources}/vcs/DiffView.cpp"
    "${editor_sources}/core/HostResources.cpp"
    "${editor_sources}/asset_editor/ShaderStudio.cpp"
    "${editor_sources}/asset_editor/StudioHost.cpp"
    "${editor_sources}/asset_editor/BehaviorPause.cpp"
    "${editor_sources}/tests/StudioChecks.cpp"
    "${editor_sources}/code/LspClient.cpp"
    "${editor_sources}/code/CppIndex.cpp"
    "${editor_sources}/code/CppSymbols.cpp"
    "${editor_sources}/code/LspProtocol.cpp"
    "${editor_sources}/code/LspServers.cpp"
    "${editor_sources}/code/LspTransport.cpp"
    "${editor_sources}/code/ReflectionCheck.cpp"
    "${editor_sources}/code/SchemaCatalog.cpp"
    "${editor_sources}/code/SlangReferences.cpp"
    "${editor_sources}/code/NativeDebugger.cpp"
    "${editor_sources}/panels/ProfilerPanel.cpp"
    "${editor_sources}/panels/NetworkLaunch.cpp"
    "${editor_sources}/panels/WorldPanel.cpp"
    "${editor_sources}/project/AssetAudit.cpp"
    "${editor_sources}/project/MegaDriveProfile.cpp"
    "${editor_sources}/inspector/MegaDriveInspector.cpp"
    "${editor_sources}/panels/AssetAuditPanel.cpp"
    "${editor_sources}/panels/ProjectTests.cpp"
    "${editor_sources}/asset_editor/DataStudio.cpp"
    "${editor_sources}/panels/TerminalPanel.cpp"
    "${editor_sources}/terminal/TerminalProcess.cpp"
    "${editor_sources}/terminal/TerminalScreen.cpp"
    ${vterm_sources})
target_include_directories(AlphaEditor PRIVATE
    "${editor_sources}"
    "${editor_sources}/asset_editor"
    "${editor_sources}/code"
    "${editor_sources}/core"
    "${editor_sources}/dialogue"
    "${editor_sources}/inspector"
    "${editor_sources}/panels"
    "${editor_sources}/play"
    "${editor_sources}/project"
    "${editor_sources}/scene"
    "${editor_sources}/tests"
    "${editor_sources}/ui"
    "${editor_sources}/vcs"
    "${vterm}/include")
if(UNIX AND NOT APPLE)
    find_library(alpha_terminal_util util)
    if(alpha_terminal_util)
        target_link_libraries(AlphaEditor PRIVATE "${alpha_terminal_util}")
    endif()
endif()
install(FILES "${vterm}/LICENSE" DESTINATION licenses RENAME libvterm.txt)
target_compile_definitions(AlphaEditor PRIVATE ALPHA_EDITOR=1 ALPHA_GAME_SCENES=1)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_definitions(AlphaEditor PRIVATE ALPHA_EDITOR_GXX="${CMAKE_CXX_COMPILER}")
endif()
if(ALPHA_SHADER_TOOLS_DIR)
    target_compile_definitions(AlphaEditor PRIVATE
        ALPHA_EDITOR_SLANGD="${ALPHA_SHADER_TOOLS_DIR}/bin/slangd${CMAKE_EXECUTABLE_SUFFIX}")
endif()
if(TARGET Alpha::Renderer)
    target_compile_definitions(AlphaEditor PRIVATE
        ALPHA_DEBUG_VULKAN=$<BOOL:$<TARGET_PROPERTY:Alpha::Renderer,ALPHA_VULKAN>>)
else()
    target_compile_definitions(AlphaEditor PRIVATE ALPHA_DEBUG_VULKAN=0)
endif()
if(PROJECT_IS_TOP_LEVEL)
    add_custom_command(TARGET AlphaEditor POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:Alpha::PortableLua>" "$<TARGET_FILE_DIR:AlphaEditor>")
    install(FILES "$<TARGET_FILE:Alpha::PortableLua>" DESTINATION bin)
else()
    include("${CMAKE_SOURCE_DIR}/cmake/Authoring.cmake")
endif()
target_link_libraries(AlphaEditor PRIVATE Alpha::Authoring Alpha::PortableLua)
target_compile_options(AlphaEditor PRIVATE "$<$<CXX_COMPILER_ID:GNU>:-O1>")
# These two translation units instantiate the workspace and studio checks
# for every tool. Keep their release code compact without changing the
# compilation profile of the engine or its consumers.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   AND ALPHA_OPTIMIZATION STREQUAL "AUTO")
    set_property(SOURCE "${editor_sources}/Main.cpp" "${editor_sources}/tests/StudioChecks.cpp"
        APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")
endif()
