include_guard(GLOBAL)

get_filename_component(alpha_project_root
    "${CMAKE_CURRENT_LIST_DIR}/.."
    ABSOLUTE)

set(alpha_preloaded
    "${alpha_project_root}/external/preloaded")

set(alpha_manager
    "${alpha_preloaded}/toolchain-manager")

include("${CMAKE_CURRENT_LIST_DIR}/EngineRoot.cmake")
if(NOT ALPHA_ENGINE_ROOT)
    alpha_discover_engine(ALPHA_ENGINE_ROOT)
endif()
set(alpha_local "")
if(ALPHA_ENGINE_ROOT)
    set(alpha_local "${ALPHA_ENGINE_ROOT}/lib/cmake/AlphaEngine")
    if(NOT EXISTS "${alpha_local}/LocalSDK.cmake")
        message(FATAL_ERROR "ALPHA_ENGINE_ROOT must point to a native AlphaEngine SDK install directory: ${ALPHA_ENGINE_ROOT}")
    endif()
    include("${alpha_local}/host-tools/SelectHost.cmake")
    alpha_select_host(alpha_project_host)
    if(ALPHA_MANAGED_TARGET STREQUAL alpha_project_host)
        message(STATUS "AlphaEngine native SDK: ${ALPHA_ENGINE_ROOT}")
        include("${alpha_local}/LocalSDK.cmake")
        return()
    endif()
endif()

alpha_discover_target_sdk(alpha_package "${ALPHA_MANAGED_TARGET}" "${alpha_local}")
if(alpha_package)
    message(STATUS "AlphaEngine target SDK: ${alpha_package}")
    set(ALPHA_HOST_TOOLS_DIR "")
    set(ALPHA_EXPECTED_SDK_TARGET "")
    set(alpha_previous_setup "${CMAKE_PROJECT_INCLUDE_BEFORE}")
    include("${alpha_package}/EditorTarget.cmake")
    if(NOT "${CMAKE_PROJECT_INCLUDE_BEFORE}" STREQUAL "${alpha_previous_setup}")
        set(alpha_target_setup "${CMAKE_PROJECT_INCLUDE_BEFORE}")
        set(CMAKE_PROJECT_INCLUDE_BEFORE "${alpha_previous_setup}" CACHE FILEPATH "" FORCE)
        include("${alpha_target_setup}")
    else()
        include("${CMAKE_TOOLCHAIN_FILE}")
    endif()
    return()
endif()

if(NOT EXISTS "${alpha_manager}/toolchains/Acquire.cmake")
    message(FATAL_ERROR "Missing toolchain for ${ALPHA_MANAGED_TARGET}. Set ALPHA_ENGINE_ROOT to the native SDK install directory or provide external/preloaded.")
endif()

if(NOT DEFINED ALPHA_TOOLCHAIN_V2_PACKAGES)
    if(NOT "$ENV{ALPHA_TOOLCHAIN_V2_PACKAGES}" STREQUAL "")
        set(ALPHA_TOOLCHAIN_V2_PACKAGES
            "$ENV{ALPHA_TOOLCHAIN_V2_PACKAGES}"
            CACHE PATH "Toolchain archives")
    else()
        set(ALPHA_TOOLCHAIN_V2_PACKAGES
            "${alpha_preloaded}/packages"
            CACHE PATH "Toolchain archives")
    endif()
endif()

include("${alpha_manager}/toolchains/Acquire.cmake")

if(NOT ALPHA_MANAGED_TARGET)
    message(FATAL_ERROR "ALPHA_MANAGED_TARGET is required")
endif()
include("${alpha_manager}/platforms/ProjectRules.cmake")
alpha_require_project_rules("${ALPHA_MANAGED_TARGET}" toolchain)

get_property(alpha_probe GLOBAL PROPERTY IN_TRY_COMPILE)
if(NOT alpha_probe)
    include("${alpha_manager}/host-tools/SelectHost.cmake")
    alpha_select_host(alpha_project_host)
    alpha_require_project_host("${ALPHA_MANAGED_TARGET}" "${alpha_project_host}")
    if(IS_DIRECTORY "${alpha_preloaded}/host-tools" AND
       NOT EXISTS "${alpha_preloaded}/host-tools/${alpha_project_host}/HostToolsManifest.json")
        message(FATAL_ERROR "This project does not include build tools for ${alpha_project_host}. Regenerate it with ALPHA_PROJECT_HOSTS=all.")
    endif()
    alpha_restore_host_permissions("${alpha_preloaded}/host-tools")
endif()
if(alpha_probe AND ALPHA_MANAGED_TOOLCHAIN_ROOT)
    # Nested compiler checks inherit the installation validated by the parent.
    set(alpha_managed_root "${ALPHA_MANAGED_TOOLCHAIN_ROOT}")
else()
    alpha_acquire_prebuilt_toolchain(
        alpha_managed_root
        "${ALPHA_MANAGED_TARGET}"
    )
endif()

if(NOT alpha_managed_root)
    message(FATAL_ERROR
        "Cannot acquire toolchain for ${ALPHA_MANAGED_TARGET}")
endif()

if(ALPHA_MANAGED_TOOLCHAIN_ROOT AND NOT ALPHA_MANAGED_TOOLCHAIN_ROOT STREQUAL alpha_managed_root)
    message(FATAL_ERROR "Managed toolchain changed. Configure with --fresh to rebuild cached objects.")
endif()
alpha_manifest_get(alpha_stream "${alpha_managed_root}/manifest.json" features lto_compatibility)
set(ALPHA_MANAGED_LTO_COMPATIBILITY "${alpha_stream}" CACHE INTERNAL "GCC LTO stream")

alpha_get_prebuilt_drivers(
    "${alpha_managed_root}"
    alpha_managed_cc
    alpha_managed_cxx
)

set(ALPHA_MANAGED_TOOLCHAIN_ROOT
    "${alpha_managed_root}"
    CACHE INTERNAL "Managed compiler installation")

alpha_project_step("${ALPHA_MANAGED_TARGET}" toolchain)

list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
    ALPHA_MANAGED_TARGET
    ALPHA_MANAGED_TOOLCHAIN_ROOT
    ALPHA_MANAGED_LTO_COMPATIBILITY
    ALPHA_TOOLCHAIN_V2_CACHE
    ALPHA_TOOLCHAIN_V2_PACKAGES
    ALPHA_TOOLCHAIN_V2_LOCK
    ALPHA_TOOLCHAIN_V2_URL
    ALPHA_TOOLCHAIN_V2_OFFLINE
    ALPHA_HOST_TOOLS_DIR
    AlphaEngine_DIR
)

list(REMOVE_DUPLICATES CMAKE_TRY_COMPILE_PLATFORM_VARIABLES)

message(STATUS "Managed target: ${ALPHA_MANAGED_TARGET}")
message(STATUS "Managed compiler: ${alpha_managed_cxx}")
