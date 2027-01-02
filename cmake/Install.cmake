install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME AlphaEngine.txt)
install(FILES src/examples/Library/CMakeLists.txt src/examples/Library/main.cpp
    src/examples/Library/snowfall.cpp src/examples/Library/replication.cpp src/examples/Library/README.md
    DESTINATION examples/Library)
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
        if(TARGET AlphaLuaJIT AND NOT WIN32)
            set(alpha_sdk_lua static)
        elseif(TARGET AlphaLuaJITRuntime OR TARGET LuaJITRuntime)
            set(alpha_sdk_lua win64)
            if(TARGET AlphaLuaJITRuntime)
                set(alpha_sdk_lua_target AlphaLuaJIT)
            else()
                set(alpha_sdk_lua_target LuaJIT)
            endif()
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
if(ANDROID)
    install(DIRECTORY src/examples/Android/ DESTINATION examples/Android)
    install(DIRECTORY cmake/android/ DESTINATION "${package_dir}/android")
    include("${CMAKE_CURRENT_LIST_DIR}/android/Lua.cmake")
    alpha_install_android_lua("${package_dir}")
    install(DIRECTORY src/engine/platform/android/ DESTINATION "${package_dir}/android/fixed"
        FILES_MATCHING PATTERN "Fixed*" PATTERN "Storage.hpp")
    install(DIRECTORY src/engine/platform/android/ DESTINATION "${package_dir}/android/full"
        PATTERN "Fixed*" EXCLUDE)
    install(FILES src/engine/platform/desktop/GameWindows.cpp
        src/engine/platform/desktop/HostServices.inc src/engine/platform/android/FixedSlots.cpp
        DESTINATION "${package_dir}/android/full")
    install(DIRECTORY tests/android/full/ DESTINATION "${package_dir}/android/tests")
    install(FILES tests/portable_lua.cpp DESTINATION "${package_dir}/android/tests" RENAME LuaTest.cpp)
    install(DIRECTORY tests/android/fixed/ DESTINATION "${package_dir}/android/tests")
    install(FILES src/engine/platform/ps1/GameWindows.cpp src/engine/platform/ps1/Shared.cpp
            src/engine/platform/ps1/Settings.cpp DESTINATION "${package_dir}/android/fixed")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/SDKManifest.cmake")
alpha_write_sdk_manifest("${package_dir}")
install(FILES "${CMAKE_CURRENT_LIST_DIR}/SDKManifest.cmake" "${CMAKE_CURRENT_LIST_DIR}/GNUStandard.cmake"
        DESTINATION ${package_dir})
if(TARGET AlphaDevice)
    if(NOT CMAKE_CROSSCOMPILING AND NOT ALPHA_SDK_TARGET_ID)
        set(alpha_local_sdk ON)
        file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/EditorSource.txt" CONTENT "@PROJECT_SOURCE_DIR@\n" @ONLY)
        install(FILES "${PROJECT_BINARY_DIR}/EditorSource.txt" DESTINATION ${package_dir})
        configure_file(cmake/LocalSDK.cmake.in LocalSDK.cmake @ONLY)
        configure_file(src/tools/editor/EditorBuild.cmake.in EditorBuild.cmake @ONLY)
        install(FILES "${PROJECT_BINARY_DIR}/LocalSDK.cmake" "${PROJECT_BINARY_DIR}/EditorBuild.cmake" DESTINATION ${package_dir})
    elseif(CMAKE_CROSSCOMPILING AND NOT ALPHA_SDK_TARGET_ID)
        configure_file(cmake/DesktopEditor.cmake.in EditorTarget.cmake @ONLY)
        install(FILES "${PROJECT_BINARY_DIR}/EditorTarget.cmake" DESTINATION ${package_dir})
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/PackTool.cmake")
    alpha_install_packer("${package_dir}")
    install(FILES cmake/Authoring.cmake DESTINATION ${package_dir})
    # The installed project generator also prepares PS1 SDKs for portable games.
    install(FILES cmake/PlayStation.cmake cmake/PlayStationGCC.cmake
            cmake/PlayStationSDK.cmake cmake/PlayStationOptimization.cmake DESTINATION ${package_dir})
    install(FILES cmake/FixedGame.cmake cmake/PanelLayout.cmake cmake/CompileCanvas.cmake cmake/Canvas.hpp.in cmake/CanvasSyntax.cmake cmake/EditorCanvas.hpp.in cmake/ui.cmake cmake/EditorCanvas.cmake cmake/EditorCanvas.lua cmake/Canvas.lua cmake/GameLimits.cmake cmake/PlatformAssets.cmake DESTINATION ${package_dir})
    install(FILES src/engine/platform/Entry.cpp DESTINATION ${package_dir}/platform)
    install(FILES src/engine/platform/desktop/Desktop.cpp src/engine/platform/desktop/DesktopRuntime.hpp src/engine/platform/desktop/HostServices.inc DESTINATION ${package_dir}/platform/desktop)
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
configure_file(cmake/AlphaEngineConfig.cmake "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/AlphaEngineConfig.cmake"
        cmake/WorldPreflight.cmake
        cmake/PlatformAssets.cmake cmake/AlphaModule.cmake cmake/AlphaGame.cmake cmake/Dialogue.cmake cmake/StyleSheet.cmake cmake/DeployRuntime.cmake cmake/SceneScripts.cmake DESTINATION ${package_dir})
install(DIRECTORY cmake/platforms DESTINATION ${package_dir}
    FILES_MATCHING PATTERN "*.cmake")
install(DIRECTORY cmake/host-tools DESTINATION ${package_dir})
install(DIRECTORY cmake/scripts DESTINATION ${package_dir}
        FILES_MATCHING PATTERN "*.in" PATTERN "*.cmake" PATTERN "*.slang" PATTERN "*.slangh" PATTERN "*.patch")
install(FILES cmake/scripts/game/megadrive/CMakeLists.txt DESTINATION ${package_dir}/scripts/game/megadrive)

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
    if(TARGET AlphaLua AND NOT TARGET AlphaLuaJIT)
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
if(ALPHA_DYNAMIC_MODULES)
    install(FILES src/examples/Plugin/CMakeLists.txt src/examples/Plugin/Drift.cpp
            src/examples/Plugin/Check.cpp src/examples/Plugin/README.md DESTINATION examples/Plugin)
    install(FILES cmake/CreatePlugin.cmake DESTINATION ${package_dir})
endif()
install(DIRECTORY cmake/project cmake/physics DESTINATION ${package_dir})
if(TARGET AlphaWidgetSchema)
    install(FILES "${PROJECT_BINARY_DIR}/tools/alpha-ui.schema.json" DESTINATION ${package_dir}/project/.vscode)
endif()
install(SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RemoveLegacyEditor.cmake")
install(DIRECTORY src/tools/editor DESTINATION ${package_dir}/project/levels/tools)
install(FILES .vscode/AlphaEngine.code-snippets DESTINATION ${package_dir}/project/.vscode)

if(ALPHA_BUILD_RENDERER AND ALPHA_BUILD_LUA AND NOT ALPHA_BUILD_EXAMPLE)
    get_target_property(sdk_modules AlphaSDK ALPHA_SYSTEMS)

    if(alpha_shader_setup)
        set(alpha_project_tools COMMAND ${alpha_shader_setup})
    endif()

    set(ALPHA_WINDOWS_PACKAGE "" CACHE PATH "Optional installed Windows SDK")
    set(ALPHA_WINDOWS_TOOLCHAIN "" CACHE PATH "Optional host-runnable MinGW toolchain")
    option(ALPHA_PORTABLE_CONFIGURED_SDKS "Package separate Debug and Release SDKs" OFF)
    set(ALPHA_CONFIGURED_SDK_ROOT "${PROJECT_SOURCE_DIR}/build" CACHE PATH "Root containing configured SDKs")
    set(ALPHA_CONFIGURED_DEBUG_SDK_ROOT "" CACHE PATH "Optional independent Debug SDK tree")
    set(ALPHA_CONFIGURED_RELEASE_SDK_ROOT "" CACHE PATH "Optional independent Release SDK tree")
    set(ALPHA_CONFIGURED_HOST_TOOLS_DIR "${ALPHA_CONFIGURED_SDK_ROOT}/release-host-tools" CACHE PATH "Independent HOST packages")
    if(CMAKE_HOST_WIN32)
        set(alpha_ps1_package PSn00bSDK-0.24-win32)
    else()
        set(alpha_ps1_package PSn00bSDK-0.24-Linux)
    endif()
    set(ALPHA_CONFIGURED_PS1_SDK "${ALPHA_CONFIGURED_SDK_ROOT}/tools/ps1/${alpha_ps1_package}" CACHE PATH "PSn00bSDK platform libraries")
    set(ALPHA_CONFIGURED_TOOLCHAIN_PACKAGES "${ALPHA_CONFIGURED_SDK_ROOT}/packages/v2-lto" CACHE PATH "V2 compiler archives and lock")
    option(ALPHA_PROJECT_EMBED_ARCHIVES "Include the selected V2 compiler archives" OFF)

    option(ALPHA_PROJECT_EMBED_TOOLCHAINS
        "Embed compiler installations in generated projects" OFF)
    foreach(target IN ITEMS AlphaProject AlphaPortableProject)
        if(target STREQUAL "AlphaPortableProject"
                AND ALPHA_PORTABLE_CONFIGURED_SDKS AND NOT ALPHA_PROJECT_EMBED_TOOLCHAINS)
            set(selection)
            foreach(key IN ITEMS ALPHA_PROJECT_TARGETS ALPHA_PROJECT_HOSTS)
                if(DEFINED ${key})
                    list(JOIN ${key} "," csv)
                    list(APPEND selection "-D${key}=${csv}")
                endif()
            endforeach()
            add_custom_target(${target}
                COMMAND "${CMAKE_COMMAND}" ${selection}
                    "-DALPHA_PORTABLE_CONFIGURED_SDKS=ON"
                    "-DALPHA_PROJECT_DIR=${ALPHA_PROJECT_DIR}"
                    "-DALPHA_CONFIGURED_SDK_ROOT=${ALPHA_CONFIGURED_SDK_ROOT}"
                    "-DALPHA_CONFIGURED_DEBUG_SDK_ROOT=${ALPHA_CONFIGURED_DEBUG_SDK_ROOT}"
                    "-DALPHA_CONFIGURED_RELEASE_SDK_ROOT=${ALPHA_CONFIGURED_RELEASE_SDK_ROOT}"
                    "-DALPHA_CONFIGURED_HOST_TOOLS_DIR=${ALPHA_CONFIGURED_HOST_TOOLS_DIR}"
                    "-DALPHA_CONFIGURED_PS1_SDK=${ALPHA_CONFIGURED_PS1_SDK}"
                    "-DALPHA_CONFIGURED_TOOLCHAIN_PACKAGES=${ALPHA_CONFIGURED_TOOLCHAIN_PACKAGES}"
                    "-DALPHA_PROJECT_EMBED_ARCHIVES=${ALPHA_PROJECT_EMBED_ARCHIVES}"
                    -P "${PROJECT_SOURCE_DIR}/cmake/scripts/CreateProject.cmake"
                WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
                VERBATIM)
            continue()
        endif()
        set(console "")
        set(portable "")

        if(target STREQUAL "AlphaPortableProject")
            alpha_bootstrap_args(bootstrap_args)
            set(console
                COMMAND "${CMAKE_COMMAND}" --preset sdk-ps1 ${bootstrap_args}
                COMMAND "${CMAKE_COMMAND}" --build --preset sdk-ps1
            )

            set(portable
                "-DALPHA_PORTABLE_CONFIGURED_SDKS=${ALPHA_PORTABLE_CONFIGURED_SDKS}"
                "-DALPHA_PROJECT_EMBED_TOOLCHAINS=${ALPHA_PROJECT_EMBED_TOOLCHAINS}"
                "-DALPHA_CONFIGURED_SDK_ROOT=${PROJECT_SOURCE_DIR}/build"
                "-DALPHA_PS1_PACKAGE=${PROJECT_SOURCE_DIR}/build/engine-sdk-ps1/install"
                "-DALPHA_WINDOWS_PACKAGE=${ALPHA_WINDOWS_PACKAGE}"
                "-DALPHA_WINDOWS_TOOLCHAIN=${ALPHA_WINDOWS_TOOLCHAIN}"
                "-DALPHA_CROSS_DESKTOP_FILE=${PROJECT_SOURCE_DIR}/cmake/CrossDesktop.cmake"
            )
        endif()

        add_custom_target(${target}
            ${alpha_project_tools}

            COMMAND "${CMAKE_COMMAND}"
                --install "${PROJECT_BINARY_DIR}"
                --config "$<CONFIG>"

            ${console}

            COMMAND "${CMAKE_COMMAND}"
                "-DALPHA_SHADER_TOOLS_DIR=${ALPHA_SHADER_TOOLS_DIR}"
                "-DALPHA_PROJECT_DIR=${ALPHA_PROJECT_DIR}"
                "-DALPHA_GCC_INSTALL_DIR=${ALPHA_GCC_INSTALL_DIR}"
                "-DALPHA_GCC_VERSION=${ALPHA_GCC_VERSION}"
                ${portable}
                -P "${CMAKE_INSTALL_PREFIX}/${package_dir}/scripts/CreateProject.cmake"

            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            VERBATIM
        )

        add_dependencies(${target} AlphaTool ${sdk_modules})
    endforeach()
endif()

install(DIRECTORY tests/benchmarks DESTINATION . FILES_MATCHING PATTERN "*.cpp" PATTERN "*.lua" PATTERN "CMakeLists.txt")

install(FILES src/tools/ComponentCatalog.cpp DESTINATION lib/cmake/tools)

# Install the Superbuild entry point.
install(
    FILES
        "${CMAKE_CURRENT_LIST_DIR}/scripts/superbuild/CMakeLists.txt"
    DESTINATION
        lib/cmake/AlphaEngine/scripts/superbuild
)

# AlphaEngine V2 toolchain manager
install(
    DIRECTORY "${PROJECT_SOURCE_DIR}/cmake/toolchains/"
    DESTINATION "${package_dir}/toolchains"
    FILES_MATCHING
    PATTERN "*.cmake"
    PATTERN "*.cpp"
    PATTERN "*.json"
    PATTERN "*.patch"
    PATTERN "__pycache__" EXCLUDE
)

install(
    FILES "${PROJECT_SOURCE_DIR}/cmake/CrossDesktop.cmake"
    DESTINATION "${package_dir}"
)


install(FILES
    "${CMAKE_CURRENT_LIST_DIR}/Optimization.cmake"
    DESTINATION ${package_dir})


install(FILES
    "${CMAKE_CURRENT_LIST_DIR}/DesktopOptimization.cmake"
    DESTINATION ${package_dir})

if(alpha_local_sdk)
    install(SCRIPT "${CMAKE_CURRENT_LIST_DIR}/project/EngineRoot.cmake")
    install(CODE [[file(TOUCH "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/lib/cmake/AlphaEngine/sdk.stamp")]])
    install(CODE [[alpha_register_engine("${CMAKE_INSTALL_PREFIX}")]])
endif()
