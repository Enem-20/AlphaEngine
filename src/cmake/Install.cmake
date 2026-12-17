set_target_properties(AlphaSDK PROPERTIES EXPORT_NAME SDK)
install(TARGETS AlphaSDK EXPORT AlphaEngineTargets
    RUNTIME DESTINATION bin LIBRARY DESTINATION bin ARCHIVE DESTINATION lib)
if(NOT ALPHA_DYNAMIC_MODULES)
    install(TARGETS ufbx EXPORT AlphaEngineTargets ARCHIVE DESTINATION lib)
    if(TARGET SDL3Runtime)
        set(alpha_sdk_sdl win64)
    elseif((ALPHA_BUILD_RENDERER OR ALPHA_BUILD_AUDIO_PLAYBACK) AND NOT alpha_built_sdl)
        set(alpha_sdk_sdl system)
    endif()
    if(TARGET AlphaLua)
        get_target_property(lua_deps AlphaLua LINK_LIBRARIES)
        if(TARGET LuaJITRuntime)
            set(alpha_sdk_lua win64)
        elseif("PkgConfig::LUAJIT" IN_LIST lua_deps)
            set(alpha_sdk_lua pkgconfig)
        endif()
    endif()
    if(ALPHA_REMOTE_ASSETS)
        set(alpha_sdk_sync ON)
    endif()
endif()
install(DIRECTORY "${PROJECT_BINARY_DIR}/sdk/include/" DESTINATION include)
install(DIRECTORY "${PROJECT_BINARY_DIR}/external/ThreadManagement/include/" DESTINATION include)
install(DIRECTORY "${ALPHA_RESOURCE_DIR}/src/" DESTINATION include/Alpha/ResourceManagement
        FILES_MATCHING PATTERN "*.hpp" PATTERN "Registry.hpp" EXCLUDE)
foreach(path IN ITEMS "${ALPHA_RESOURCE_DIR}" "${ALPHA_THREAD_DIR}")
    cmake_path(GET path FILENAME lib)
    install(FILES "${path}/LICENSE" DESTINATION licenses RENAME "${lib}.txt")
endforeach()

set(package_dir lib/cmake/AlphaEngine)
if(TARGET AlphaDevice)
    install(FILES src/cmake/FixedGame.cmake src/cmake/GameLimits.cmake src/cmake/PlatformAssets.cmake DESTINATION ${package_dir})
    install(FILES src/engine/platform/Entry.cpp DESTINATION ${package_dir}/platform)
    install(FILES src/engine/platform/desktop/Desktop.cpp src/engine/platform/desktop/DesktopRuntime.hpp DESTINATION ${package_dir}/platform/desktop)
endif()
if(TARGET AlphaUI)
    install(DIRECTORY src/modules/ui/assets/ DESTINATION ${package_dir}/ui-assets)
endif()
if(TARGET AlphaRenderer)
    set_target_properties(AlphaRenderer PROPERTIES ALPHA_VULKAN "${ALPHA_BUILD_VULKAN}")
    set_property(TARGET AlphaRenderer APPEND PROPERTY EXPORT_PROPERTIES ALPHA_VULKAN)
endif()
include(CMakePackageConfigHelpers)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMinorVersion)
install(FILES "${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake" DESTINATION ${package_dir})
install(EXPORT AlphaEngineTargets NAMESPACE Alpha:: DESTINATION ${package_dir})
configure_file(src/cmake/AlphaEngineConfig.cmake "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake"
        src/cmake/PlatformAssets.cmake src/cmake/AlphaModule.cmake src/cmake/AlphaGame.cmake src/cmake/DeployRuntime.cmake src/cmake/SceneScripts.cmake DESTINATION ${package_dir})
install(DIRECTORY src/cmake/scripts DESTINATION ${package_dir}
        FILES_MATCHING PATTERN "*.in" PATTERN "*.cmake" PATTERN "*.py" PATTERN "*.slang" PATTERN "*.slangh")

install(FILES "${ALPHA_RENDERER_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME AlphaRenderer.txt)
install(FILES "${ALPHA_UFBX_DIR}/LICENSE" DESTINATION licenses RENAME ufbx.txt)
install(FILES "${ALPHA_STB_DIR}/LICENSE" DESTINATION licenses RENAME stb.txt)
install(FILES "${ALPHA_DR_WAV_DIR}/LICENSE" DESTINATION licenses RENAME dr_wav.txt)

if(ALPHA_BUNDLE_RUNTIME AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING
        AND ALPHA_DYNAMIC_MODULES)
    install(RUNTIME_DEPENDENCY_SET AlphaRuntime
        PRE_INCLUDE_REGEXES "^lib(SDL3|luajit[^/]*)[.]so"
        PRE_EXCLUDE_REGEXES ".*"
        LIBRARY DESTINATION bin)
    if(TARGET AlphaLua)
        install(FILES "${ALPHA_LUAJIT_DIR}/COPYRIGHT" DESTINATION licenses RENAME LuaJIT.txt)
    endif()
    if(TARGET SDL3::SDL3 AND NOT alpha_built_sdl)
        install(FILES "${ALPHA_SDL_DIR}/LICENSE.txt" DESTINATION licenses RENAME SDL3.txt)
    endif()
endif()

if(alpha_built_sdl)
    get_target_property(alpha_sdl_target SDL3::SDL3 ALIASED_TARGET)
    install(TARGETS ${alpha_sdl_target} SDL3_Headers EXPORT AlphaEngineTargets
        RUNTIME DESTINATION bin LIBRARY DESTINATION bin ARCHIVE DESTINATION lib)
    install(DIRECTORY "${ALPHA_SDL_SOURCE_DIR}/include/SDL3" DESTINATION include)
    install(FILES "${ALPHA_SDL_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME SDL3.txt)
endif()
if(TARGET AlphaRenderer AND ALPHA_BUILD_VULKAN)
    install(FILES "${ALPHA_LOGGER_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME AlphaMetaLogger.txt)
endif()

install(DIRECTORY src/examples/AlphaDemo
        DESTINATION examples PATTERN "build" EXCLUDE PATTERN "CMakeUserPresets.json" EXCLUDE)
install(FILES .luarc.json DESTINATION examples/AlphaDemo)
install(DIRECTORY src/cmake/project DESTINATION ${package_dir})
install(FILES .vscode/AlphaEngine.code-snippets DESTINATION ${package_dir}/project/.vscode)
if(ALPHA_BUILD_RENDERER AND ALPHA_BUILD_LUA AND NOT ALPHA_BUILD_EXAMPLE)
    get_target_property(sdk_modules AlphaSDK ALPHA_SYSTEMS)
    if(alpha_shader_setup)
        set(alpha_project_tools COMMAND ${alpha_shader_setup})
    endif()
    foreach(target IN ITEMS AlphaProject AlphaPortableProject)
        set(console "")
        set(portable "")
        if(target STREQUAL "AlphaPortableProject")
            set(console COMMAND "${CMAKE_COMMAND}" --workflow --preset sdk-ps1)
            set(portable "-DALPHA_PS1_PACKAGE=${PROJECT_SOURCE_DIR}/build/engine-sdk-ps1/install")
        endif()
        add_custom_target(${target}
            ${alpha_project_tools}
            COMMAND "${CMAKE_COMMAND}" --install "${PROJECT_BINARY_DIR}" --config "$<CONFIG>"
            ${console}
            COMMAND "${CMAKE_COMMAND}" "-DALPHA_SHADER_TOOLS_DIR=${ALPHA_SHADER_TOOLS_DIR}"
                "-DALPHA_PROJECT_DIR=${ALPHA_PROJECT_DIR}" ${portable}
                -P "${CMAKE_INSTALL_PREFIX}/${package_dir}/scripts/CreateProject.cmake"
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
        add_dependencies(${target} AlphaTool ${sdk_modules})
    endforeach()
endif()
install(DIRECTORY tests/benchmarks DESTINATION . FILES_MATCHING PATTERN "*.cpp" PATTERN "*.lua" PATTERN "CMakeLists.txt")

install(FILES src/tools/ComponentCatalog.cpp DESTINATION lib/cmake/tools)
