include("${CMAKE_CURRENT_LIST_DIR}/SDKVersion.cmake")
alpha_check_project_sdk("${CMAKE_CURRENT_LIST_DIR}" "${PROJECT_SOURCE_DIR}")
set(AlphaEngine_DYNAMIC_MODULES "@ALPHA_DYNAMIC_MODULES@")
if(ALPHA_EXPECTED_SDK_TARGET)
    include("${CMAKE_CURRENT_LIST_DIR}/SDKManifest.cmake")
    string(TOLOWER "${CMAKE_BUILD_TYPE}" sdk_config)
    alpha_check_sdk_manifest("${CMAKE_CURRENT_LIST_DIR}" "${ALPHA_EXPECTED_SDK_TARGET}" "${sdk_config}")
endif()
if(NOT "@ALPHA_ARM_TARGET@" STREQUAL "")
    include("${CMAKE_CURRENT_LIST_DIR}/platforms/Arm.cmake")
    alpha_validate_arm_target("@ALPHA_ARM_TARGET@")
elseif(ALPHA_ARM_TARGET OR ANDROID OR
       (CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|ARM|aarch64|AARCH64)"))
    message(FATAL_ERROR "This AlphaEngine SDK does not target ARM. Select the matching ARM SDK.")
endif()
include(CMakeFindDependencyMacro)
find_dependency(Threads)
if("@alpha_sdk_sdl@" STREQUAL "system")
    find_dependency(SDL3 CONFIG)
elseif("@alpha_sdk_sdl@" STREQUAL "win64" AND NOT TARGET SDL3)
    add_library(SDL3 SHARED IMPORTED)
    set_target_properties(SDL3 PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_LIST_DIR}/../../../bin/SDL3.dll"
        IMPORTED_IMPLIB "${CMAKE_CURRENT_LIST_DIR}/../../libSDL3.dll.a")
endif()
if("@alpha_sdk_lua@" STREQUAL "pkgconfig")
    find_dependency(PkgConfig)
    pkg_check_modules(LUAJIT REQUIRED IMPORTED_TARGET luajit)
elseif("@alpha_sdk_lua@" STREQUAL "static" AND NOT TARGET AlphaLuaJIT)
    add_library(AlphaLuaJIT STATIC IMPORTED)
    set_target_properties(AlphaLuaJIT PROPERTIES IMPORTED_LOCATION "${CMAKE_CURRENT_LIST_DIR}/../../libluajit.a")
elseif("@alpha_sdk_lua@" STREQUAL "win64" AND NOT TARGET "@alpha_sdk_lua_target@")
    add_library("@alpha_sdk_lua_target@" SHARED IMPORTED)
    set_target_properties("@alpha_sdk_lua_target@" PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_LIST_DIR}/../../../bin/lua51.dll"
        IMPORTED_IMPLIB "${CMAKE_CURRENT_LIST_DIR}/../../libluajit-5.1.dll.a")
endif()
if("@alpha_sdk_sync@" STREQUAL "ON")
    find_dependency(CURL 7.84)
    find_dependency(OpenSSL 1.1 COMPONENTS Crypto)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/AlphaEngineTargets.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/GNUStandard.cmake")
get_filename_component(alpha_sdk_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(AlphaEngine_RUNTIME_DIR "${alpha_sdk_root}/bin")
if(TARGET Alpha::Engine)
    set(AlphaEngine_Engine_FOUND TRUE)
elseif(AlphaEngine_FIND_REQUIRED_Engine)
    set(AlphaEngine_FOUND FALSE)
    set(AlphaEngine_NOT_FOUND_MESSAGE "This SDK does not export Alpha::Engine.")
    return()
endif()
# An existing application can own its main(), compiler policy and asset pipeline.
# Keep the default game SDK path for unqualified and Authoring requests.
if(AlphaEngine_FIND_COMPONENTS STREQUAL "Engine")
    return()
endif()
set(ALPHA_HOST_TOOLS_DIR "$ENV{ALPHA_HOST_TOOLS_DIR}"
    CACHE PATH "Root directory containing AlphaEngine host packages")

if(ALPHA_HOST_TOOLS_DIR)
    include("${CMAKE_CURRENT_LIST_DIR}/host-tools/SelectHost.cmake")

    alpha_select_host(alpha_host_id)

    get_filename_component(alpha_host_root
        "${ALPHA_HOST_TOOLS_DIR}/${alpha_host_id}" ABSOLUTE)

    if(NOT IS_DIRECTORY "${alpha_host_root}/bin")
        message(FATAL_ERROR
            "Missing AlphaEngine host package: ${alpha_host_root}")
    endif()
    if(AlphaEngine_VERSION AND COMMAND alpha_check_sdk_host AND EXISTS "${alpha_host_root}/HostToolsManifest.json")
        alpha_check_sdk_host("${alpha_host_root}/HostToolsManifest.json" "${AlphaEngine_VERSION}")
    endif()

    if(NOT ALPHA_SHADER_TOOLS_DIR)
        set(ALPHA_SHADER_TOOLS_DIR "${alpha_host_root}")
    endif()
endif()

if(NOT TARGET Alpha::Tool)
    if(ALPHA_HOST_TOOLS_DIR)
        alpha_host_executable(tool "${ALPHA_HOST_TOOLS_DIR}" AlphaTool)
    else()
        set(tool "${CMAKE_CURRENT_LIST_DIR}/../tools/AlphaTool")
        if(CMAKE_HOST_WIN32)
            string(APPEND tool ".exe")
        endif()
    endif()

    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR
            "AlphaTool not found: ${tool}. Set ALPHA_HOST_TOOLS_DIR.")
    endif()

    execute_process(
        COMMAND "${tool}" --help
        RESULT_VARIABLE tool_status
        OUTPUT_QUIET
        ERROR_QUIET
        TIMEOUT 15)

    if(NOT "${tool_status}" STREQUAL "0")
        message(FATAL_ERROR
            "AlphaTool cannot execute on this host: ${tool}")
    endif()

    add_executable(Alpha::Tool IMPORTED GLOBAL)
    set_target_properties(Alpha::Tool PROPERTIES
        IMPORTED_LOCATION "${tool}")

    message(STATUS "AlphaEngine host tool: ${tool}")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/AlphaModule.cmake")
option(ALPHA_LUA_HINTS "Generate Lua Language Server annotations for games" "@ALPHA_LUA_HINTS@")

include("${CMAKE_CURRENT_LIST_DIR}/DesktopOptimization.cmake")
set(AlphaEngine_CPU "@ALPHA_CPU@")
alpha_initialize_optimization()

include("${CMAKE_CURRENT_LIST_DIR}/AlphaGame.cmake")
set(ALPHA_ENGINE_ROOT "${alpha_sdk_root}")
if("Authoring" IN_LIST AlphaEngine_FIND_COMPONENTS)
    include("${CMAKE_CURRENT_LIST_DIR}/Authoring.cmake")
    set(AlphaEngine_Authoring_FOUND TRUE)
endif()
