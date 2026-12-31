
cmake_minimum_required(VERSION 3.28...3.30)

# Configured managed projects use independent target SDKs and HOST packages.
# No legacy compiler or installed bootstrap SDK is needed.
if(ALPHA_PORTABLE_CONFIGURED_SDKS AND NOT ALPHA_PROJECT_EMBED_TOOLCHAINS)
    include("${CMAKE_CURRENT_LIST_DIR}/CreateConfiguredProject.cmake")
    return()
endif()

get_filename_component(
    sdk
    "${CMAKE_CURRENT_LIST_DIR}/../../../.."
    ABSOLUTE
)

include("${CMAKE_CURRENT_LIST_DIR}/GameTemplate.cmake")
if(ALPHA_PS1_PACKAGE)
    alpha_select_game_template()
    if(ALPHA_PROJECT_RUNTIME STREQUAL "desktop")
        message(FATAL_ERROR "PS1 requires ALPHA_PROJECT_RUNTIME=packed")
    endif()
    set(demo "${CMAKE_CURRENT_LIST_DIR}/../project/portable/game")
    set(default_name PortableGame)

    if(NOT EXISTS "${ALPHA_PS1_PACKAGE}/lib/cmake/AlphaEngine/AlphaEngineTargets.cmake")
        message(FATAL_ERROR
            "Build sdk-ps1 before generating a portable project."
        )
    endif()
else()
    if(NOT DEFINED ALPHA_PROJECT_TEMPLATE)
        set(ALPHA_PROJECT_TEMPLATE "$ENV{ALPHA_PROJECT_TEMPLATE}")
    endif()
    if(NOT ALPHA_PROJECT_TEMPLATE STREQUAL "demo")
        if(NOT DEFINED ALPHA_PROJECT_RUNTIME AND "$ENV{ALPHA_PROJECT_RUNTIME}" STREQUAL "")
            set(ALPHA_PROJECT_RUNTIME desktop)
        endif()
        alpha_select_game_template()
    endif()
    set(demo "${sdk}/examples/AlphaDemo")
    set(default_name MyGame)
endif()

if(ALPHA_PORTABLE_CONFIGURED_SDKS)
    if(NOT ALPHA_PS1_PACKAGE)
        message(FATAL_ERROR "Configured SDK packaging requires a portable project")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/../SDKManifest.cmake")
    set(configured_platforms linux ps1)
    if(ALPHA_WINDOWS_PACKAGE)
        list(APPEND configured_platforms windows)
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/../platforms/Registry.cmake")
    alpha_target_list(targets)
    foreach(platform IN LISTS configured_platforms)
        set(matches)
        foreach(target IN LISTS targets)
            alpha_target_get("${target}" PRESET preset)
            if(preset STREQUAL platform)
                list(APPEND matches "${target}")
            endif()
        endforeach()
        list(LENGTH matches count)
        if(NOT count EQUAL 1)
            message(FATAL_ERROR "Expected one concrete target for portable preset ${platform}: ${matches}")
        endif()
        set(configured_target_${platform} "${matches}")
        foreach(config IN ITEMS debug release)
            set(package "${ALPHA_CONFIGURED_SDK_ROOT}/sdk/${matches}/${config}")
            if(NOT EXISTS "${package}/lib/cmake/AlphaEngine/AlphaEngineConfig.cmake"
                OR NOT EXISTS "${package}/lib/cmake/AlphaEngine/AlphaEngineTargets.cmake")
                message(FATAL_ERROR "Missing configured SDK: ${package}. Build sdk-all-${config} first.")
            endif()
            alpha_check_sdk_manifest("${package}/lib/cmake/AlphaEngine" "${matches}" "${config}")
        endforeach()
    endforeach()
endif()

set(templates "${CMAKE_CURRENT_LIST_DIR}/../project")

if(NOT EXISTS "${sdk}/lib/cmake/AlphaEngine/AlphaEngineTargets.cmake"
    OR NOT EXISTS "${demo}/main.cpp")

    message(FATAL_ERROR
        "Run CreateProject.cmake from an installed SDK "
        "(cmake --workflow --preset sdk)."
    )
endif()

# ============================================================
# Project directory
# ============================================================

if(NOT ALPHA_PROJECT_DIR)
    set(ALPHA_PROJECT_DIR "$ENV{ALPHA_PROJECT_DIR}")
endif()

if(NOT ALPHA_PROJECT_DIR)
    set(ALPHA_PROJECT_DIR "build/projects/${default_name}")
endif()

cmake_path(
    ABSOLUTE_PATH ALPHA_PROJECT_DIR
    NORMALIZE
    OUTPUT_VARIABLE out
)

cmake_path(GET out FILENAME folder)

if(NOT folder)
    cmake_path(GET out PARENT_PATH out)
    cmake_path(GET out FILENAME folder)
endif()

if(EXISTS "${out}" OR IS_SYMLINK "${out}")
    message(FATAL_ERROR
        "Project path already exists: ${out}. "
        "Set ALPHA_PROJECT_DIR to a new path."
    )
endif()

string(MAKE_C_IDENTIFIER "${folder}" GAME_NAME)

if(GAME_NAME MATCHES "^(all|clean|help|install|test|package|GameScripts)$")
    message(FATAL_ERROR
        "Reserved target name: ${GAME_NAME}. "
        "Choose a different project folder."
    )
endif()

# ============================================================
# GCC toolchain validation
# ============================================================

if(NOT ALPHA_GCC_VERSION)
    set(ALPHA_GCC_VERSION "16.2")
endif()

if(NOT ALPHA_GCC_INSTALL_DIR)
    set(ALPHA_GCC_INSTALL_DIR "$ENV{ALPHA_GCC_INSTALL_DIR}")
endif()

if(NOT ALPHA_GCC_INSTALL_DIR)
    message(FATAL_ERROR
        "ALPHA_GCC_INSTALL_DIR is not specified.\n"
        "Run the AlphaProject or AlphaPortableProject target."
    )
endif()

if(CMAKE_HOST_WIN32)
    set(compiler_suffix ".exe")
else()
    set(compiler_suffix "")
endif()

if(NOT EXISTS "${ALPHA_GCC_INSTALL_DIR}/bin/gcc${compiler_suffix}"
    OR NOT EXISTS "${ALPHA_GCC_INSTALL_DIR}/bin/g++${compiler_suffix}")

    message(FATAL_ERROR
        "Missing GCC toolchain: ${ALPHA_GCC_INSTALL_DIR}"
    )
endif()

# ============================================================
# Preloaded dependencies
# ============================================================

if(ALPHA_WINDOWS_PACKAGE OR ALPHA_WINDOWS_TOOLCHAIN)
    if(NOT ALPHA_PS1_PACKAGE OR NOT ALPHA_WINDOWS_PACKAGE OR NOT ALPHA_WINDOWS_TOOLCHAIN)
        message(FATAL_ERROR "Windows portable generation requires both Windows SDK and toolchain")
    endif()
    foreach(path IN ITEMS
        "${ALPHA_WINDOWS_PACKAGE}/lib/cmake/AlphaEngine/AlphaEngineTargets.cmake"
        "${ALPHA_WINDOWS_PACKAGE}/lib/cmake/tools/AlphaTool${compiler_suffix}"
        "${ALPHA_WINDOWS_TOOLCHAIN}/bin/x86_64-w64-mingw32-g++${compiler_suffix}"
        "${ALPHA_CROSS_DESKTOP_FILE}")
        if(NOT EXISTS "${path}")
            message(FATAL_ERROR "Missing Windows project dependency: ${path}")
        endif()
    endforeach()
    execute_process(COMMAND "${ALPHA_WINDOWS_TOOLCHAIN}/bin/x86_64-w64-mingw32-g++${compiler_suffix}" -dumpmachine
        RESULT_VARIABLE status OUTPUT_VARIABLE machine OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status EQUAL 0 OR NOT machine STREQUAL "x86_64-w64-mingw32")
        message(FATAL_ERROR "Invalid host-runnable Windows compiler")
    endif()
endif()

set(preloaded "${out}/external/preloaded")

# Managed portable toolchains V2
option(ALPHA_PROJECT_EMBED_TOOLCHAINS
    "Copy complete compiler installations into generated projects" OFF)

set(alpha_managed_project OFF)

if(ALPHA_PS1_PACKAGE AND NOT ALPHA_PROJECT_EMBED_TOOLCHAINS)
    set(alpha_managed_project ON)

    set(manager_source "${CMAKE_CURRENT_LIST_DIR}/..")
    set(manager_dest "${preloaded}/toolchain-manager")

    foreach(required IN ITEMS
        toolchains/Acquire.cmake
        toolchains/ResolveV2.cmake
        toolchains/Toolchains.v2.lock.json
        host-tools/HostABI.cmake
        platforms/Registry.cmake
        CrossDesktop.cmake
        project/ManagedToolchain.cmake
        project/EngineRoot.cmake
    )
        if(NOT EXISTS "${manager_source}/${required}")
            message(FATAL_ERROR
                "Installed SDK is missing ${required}")
        endif()
    endforeach()

    file(COPY
        "${manager_source}/toolchains"
        "${manager_source}/host-tools"
        "${manager_source}/platforms"
        DESTINATION "${manager_dest}"
        PATTERN "__pycache__" EXCLUDE
    )

    file(COPY
        "${manager_source}/CrossDesktop.cmake"
        DESTINATION "${manager_dest}"
    )

    file(MAKE_DIRECTORY "${out}/cmake")

    file(COPY
        "${manager_source}/project/ManagedToolchain.cmake"
        "${manager_source}/project/EngineRoot.cmake"
        DESTINATION "${out}/cmake"
    )
endif()

# ============================================================
# Deploy GCC toolchain
# ============================================================

set(toolchain
    "${preloaded}/toolchains/gcc-${ALPHA_GCC_VERSION}"
)

message(STATUS
    "Deploying GCC toolchain:\n"
    "  Source: ${ALPHA_GCC_INSTALL_DIR}\n"
    "  Destination: ${toolchain}"
)

if(NOT alpha_managed_project)
    file(MAKE_DIRECTORY "${toolchain}")

    file(COPY "${ALPHA_GCC_INSTALL_DIR}/"
        DESTINATION "${toolchain}"
        USE_SOURCE_PERMISSIONS
        PATTERN ".alpha-installed" EXCLUDE
    )

    if(NOT EXISTS "${toolchain}/bin/gcc${compiler_suffix}"
        OR NOT EXISTS "${toolchain}/bin/g++${compiler_suffix}")
        message(FATAL_ERROR "Failed to deploy GCC toolchain")
    endif()
else()
    set(toolchain "Shared V2 cache")
endif()

message(STATUS "GCC toolchain deployed successfully")

# Relative paths for project templates.

set(ALPHA_PROJECT_GCC
    "external/preloaded/toolchains/gcc-${ALPHA_GCC_VERSION}/bin/gcc${compiler_suffix}"
)

set(ALPHA_PROJECT_GXX
    "external/preloaded/toolchains/gcc-${ALPHA_GCC_VERSION}/bin/g++${compiler_suffix}"
)

# ============================================================
# Shader tools
# ============================================================

if(NOT ALPHA_SHADER_TOOLS_DIR)
    set(ALPHA_SHADER_TOOLS_DIR "$ENV{ALPHA_SHADER_TOOLS_DIR}")
endif()

if(NOT ALPHA_SHADER_TOOLS_DIR)
    set(ALPHA_SHADER_TOOLS_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/build/shader-tools"
    )
endif()

include("${CMAKE_CURRENT_LIST_DIR}/shaders/CopyShaderTools.cmake")

alpha_copy_shader_tools(
    "${ALPHA_SHADER_TOOLS_DIR}"
    "${preloaded}/shader-tools"
)

if(NOT ALPHA_SHADER_TOOLS_COPIED)
    message(FATAL_ERROR
        "Missing complete shader tool package in "
        "${ALPHA_SHADER_TOOLS_DIR}. "
        "Run cmake -P "
        "\"${CMAKE_CURRENT_LIST_DIR}/ShaderTools.cmake\" "
        "or set ALPHA_SHADER_TOOLS_DIR."
    )
endif()

# ============================================================
# Engine SDK
# ============================================================

set(engine "${preloaded}/implibs/AlphaEngine")

if(ALPHA_PS1_PACKAGE)
    file(COPY "${ALPHA_PS1_PACKAGE}/"
        DESTINATION "${engine}/ps1"
    )

    set(engine "${engine}/desktop")
endif()

set(exclusions
    PATTERN "BuildPlayStation*.cmake" EXCLUDE
)


file(COPY
    "${sdk}/include"
    "${sdk}/lib"
    "${sdk}/licenses"
    DESTINATION "${engine}"
    ${exclusions}
    PATTERN "project" EXCLUDE
    PATTERN "CreateProject.cmake" EXCLUDE
    PATTERN "CopyShaderTools.cmake" EXCLUDE
)

if(ALPHA_PROJECT_TEMPLATE MATCHES "^(empty|levels)$")
    file(COPY "${templates}/starter" "${templates}/levels"
        DESTINATION "${engine}/lib/cmake/AlphaEngine/project")
endif()

file(COPY "${sdk}/bin"
    DESTINATION "${engine}"
    PATTERN "assets" EXCLUDE
    PATTERN "settings.json" EXCLUDE
    PATTERN "GameScripts.*" EXCLUDE
    PATTERN "AlphaDemo*" EXCLUDE
)

# ============================================================
# Common project configuration
# ============================================================

configure_file(
    "${templates}/gitignore.in"
    "${out}/.gitignore"
    COPYONLY
)

file(COPY "${templates}/.vscode/" DESTINATION "${out}/.vscode"
    FILES_MATCHING PATTERN "extensions.json" PATTERN "*.schema.json")

# ============================================================
# Game sources
# ============================================================

if(ALPHA_PS1_PACKAGE)
    alpha_stage_game("${templates}" "${out}")
    set(templates "${templates}/portable")

    set(manifest "${ALPHA_PS1_PACKAGE}/../ps1-tools.txt")
    if(NOT EXISTS "${manifest}")
        message(FATAL_ERROR "Missing PS1 GCC tool manifest: ${manifest}")
    endif()
    file(STRINGS "${manifest}" ps1_paths)
    list(LENGTH ps1_paths count)
    if(NOT count EQUAL 3)
        message(FATAL_ERROR "Invalid PS1 tool manifest: ${manifest}")
    endif()
    list(GET ps1_paths 0 ps1_sdk)
    list(GET ps1_paths 1 ps1_gxx)
    list(GET ps1_paths 2 ps1_stdlib)
    get_filename_component(ps1_bin "${ps1_gxx}" DIRECTORY)
    get_filename_component(ps1_gcc "${ps1_bin}" DIRECTORY)
    foreach(dir IN ITEMS ps1_sdk ps1_gcc ps1_stdlib)
        if(NOT IS_DIRECTORY "${${dir}}")
            message(FATAL_ERROR "Missing PS1 tool directory: ${${dir}}")
        endif()
    endforeach()
    set(ps1_tools "${preloaded}/toolchains/ps1")
    file(COPY "${ps1_sdk}/" DESTINATION "${ps1_tools}/sdk" USE_SOURCE_PERMISSIONS)
    if(NOT alpha_managed_project)
        file(COPY "${ps1_gcc}/"
            DESTINATION "${ps1_tools}/gcc"
            USE_SOURCE_PERMISSIONS)

        file(COPY "${ps1_stdlib}/"
            DESTINATION "${ps1_tools}/stdlib"
            USE_SOURCE_PERMISSIONS)
    endif()

elseif(NOT ALPHA_PROJECT_TEMPLATE STREQUAL "demo")
    alpha_stage_game("${templates}" "${out}")
else()
    set(GAME_BUILD "alpha_add_game(\${PROJECT_NAME} CUSTOM_ENTRY MAIN src/main.cpp SCRIPTS src/scripts/cpp LUA src/scripts/lua)")
    file(COPY
        "${demo}/assets"
        "${demo}/settings.json"
        "${demo}/.luarc.json"
        DESTINATION "${out}"
    )

    file(COPY "${demo}/"
        DESTINATION "${out}/src"
        FILES_MATCHING
        PATTERN "*.hpp"
        PATTERN "scripts" EXCLUDE
        PATTERN "assets" EXCLUDE
    )

    file(COPY "${demo}/scripts"
        DESTINATION "${out}/src"
    )

    file(MAKE_DIRECTORY
        "${out}/src/loaders"
        "${out}/src/components"
    )

    file(READ "${demo}/main.cpp" main)

    string(REPLACE
        "AlphaDemo"
        "${GAME_NAME}"
        main
        "${main}"
    )

    file(WRITE "${out}/src/main.cpp" "${main}")
endif()

# ============================================================
# Generate CMake configuration
# ============================================================

foreach(file IN ITEMS CMakeLists.txt CMakePresets.json)
    configure_file(
        "${templates}/${file}.in"
        "${out}/${file}"
        @ONLY
    )
endforeach()

# ============================================================
# Generate VS Code configuration
# ============================================================

foreach(file IN ITEMS launch settings tasks)
    configure_file(
        "${templates}/.vscode/${file}.json"
        "${out}/.vscode/${file}.json"
        @ONLY
    )
endforeach()

if(ALPHA_WINDOWS_PACKAGE)
    set(windows_sdk "${preloaded}/implibs/AlphaEngine/windows")
    file(COPY "${ALPHA_WINDOWS_PACKAGE}/" DESTINATION "${windows_sdk}" USE_SOURCE_PERMISSIONS)
    if(NOT alpha_managed_project)
        file(COPY "${ALPHA_WINDOWS_TOOLCHAIN}/"
            DESTINATION "${preloaded}/toolchains/windows"
            USE_SOURCE_PERMISSIONS)

        file(COPY_FILE
            "${ALPHA_CROSS_DESKTOP_FILE}"
            "${preloaded}/toolchains/windows/CrossDesktop.cmake")
    endif()
    set(preset_file "${out}/CMakePresets.json")
    file(READ "${preset_file}" presets)
    set(configure [=[{"name":"windows","inherits":"base","toolchainFile":"${sourceDir}/external/preloaded/toolchains/windows/CrossDesktop.cmake","cacheVariables":{"ALPHA_TARGET":"windows","ALPHA_CROSS_ROOT":"${sourceDir}/external/preloaded/toolchains/windows","ALPHA_SHADER_TOOLS_DIR":"${sourceDir}/external/preloaded/shader-tools","ALPHA_LUA_HINTS":false}}]=])
    set(build [=[{"name":"windows","configurePreset":"windows"}]=])
    set(workflow [=[{"name":"windows","steps":[{"type":"configure","name":"windows"},{"type":"build","name":"windows"}]}]=])
    foreach(kind IN ITEMS configure build workflow)
        string(JSON count LENGTH "${presets}" "${kind}Presets")
        string(JSON presets SET "${presets}" "${kind}Presets" ${count} "${${kind}}")
    endforeach()
    file(WRITE "${preset_file}" "${presets}\n")
endif()

if(ALPHA_PORTABLE_CONFIGURED_SDKS)
    foreach(platform IN LISTS configured_platforms)
        foreach(config IN ITEMS debug release)
            file(COPY "${ALPHA_CONFIGURED_SDK_ROOT}/sdk/${configured_target_${platform}}/${config}/"
                DESTINATION "${preloaded}/implibs/AlphaEngine/${configured_target_${platform}}/${config}"
                USE_SOURCE_PERMISSIONS)
        endforeach()
    endforeach()
endif()

if(ALPHA_PS1_PACKAGE)
    include("${CMAKE_CURRENT_LIST_DIR}/superbuild/Generate.cmake")
    alpha_generate_groups("${out}" "${CMAKE_CURRENT_LIST_DIR}/../platforms")

    if(alpha_managed_project)
        include("${CMAKE_CURRENT_LIST_DIR}/ManagedProjectPresets.cmake")
        alpha_configure_managed_project_presets("${out}")
    endif()
endif()

# Include the optional Windows package and demo projects staged without alpha_stage_game.
include("${CMAKE_CURRENT_LIST_DIR}/../SDKVersion.cmake")
alpha_stage_sdk_lock("${out}" "")
message(STATUS "Created ${GAME_NAME}")
message(STATUS "Project directory: ${out}")
message(STATUS "GCC toolchain: ${toolchain}")
message(STATUS "Open in VS Code with: code \"${out}\"")

if(ALPHA_PS1_PACKAGE)
    return()
endif()

# ============================================================
# Desktop-specific configuration
# ============================================================

if(ALPHA_PROJECT_TEMPLATE STREQUAL "demo" AND EXISTS "${engine}/lib/cmake/AlphaEngine/ui-assets/ui/FiraSans.fnt")
    set(launch_file "${out}/.vscode/launch.json")

    file(READ "${launch_file}" launch)

    string(JSON ui GET "${launch}" configurations 0)

    string(JSON ui SET
        "${ui}"
        name
        "\"${GAME_NAME} (UI)\""
    )

    string(JSON ui SET
        "${ui}"
        args
        [=[["--ui", "--max-fps", "60"]]=]
    )

    string(JSON launch SET
        "${launch}"
        configurations 1
        "${ui}"
    )

    file(WRITE "${launch_file}" "${launch}\n")
endif()

configure_file(
    "${templates}/.vscode/AlphaEngine.code-snippets"
    "${out}/.vscode/AlphaEngine.code-snippets"
    COPYONLY
)
