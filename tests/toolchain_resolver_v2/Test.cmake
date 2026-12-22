cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.."
    ABSOLUTE)

set(ALPHA_TOOLCHAIN_V2_CACHE
    "${root}/build/validation/resolver-v2-cache"
    CACHE PATH "" FORCE)

if(NOT PACKAGES)
    set(PACKAGES "${root}/build/packages/v2-lto")
endif()
set(ALPHA_TOOLCHAIN_V2_PACKAGES
    "${PACKAGES}"
    CACHE PATH "" FORCE)

set(ALPHA_TOOLCHAIN_V2_LOCK
    "${PACKAGES}/Toolchains.v2.lock.json"
    CACHE FILEPATH "" FORCE)

set(ALPHA_TOOLCHAIN_V2_OFFLINE
    ON CACHE BOOL "" FORCE)

include("${root}/cmake/toolchains/ResolveV2.cmake")

alpha_toolchain_host_identity(
    host_os host_arch host_abi)

message(STATUS "HOST OS: ${host_os}")
message(STATUS "HOST ARCH: ${host_arch}")
message(STATUS "HOST ABI: ${host_abi}")

foreach(target IN ITEMS
    linux-x86_64
    windows-x86_64
    ps1-mipsel
)
    message(STATUS "===== Resolving ${target} =====")

    alpha_resolve_toolchain_v2(first "${target}")

    if(NOT first)
        message(FATAL_ERROR
            "Cannot resolve toolchain: ${target}")
    endif()

    if(NOT EXISTS "${first}/manifest.json")
        message(FATAL_ERROR
            "Installed manifest missing")
    endif()

    alpha_manifest_get(
        triple "${first}/manifest.json" target triple)

    alpha_manifest_get(
        version "${first}/manifest.json" version)

    alpha_manifest_identity(
        identity "${first}/manifest.json")

    alpha_resolve_toolchain_v2(second "${target}")

    if(NOT first STREQUAL second)
        message(FATAL_ERROR
            "Toolchain cache reuse failed")
    endif()

    message(STATUS "Target triple: ${triple}")
    message(STATUS "Version: ${version}")
    message(STATUS "Identity: ${identity}")
    message(STATUS "Root: ${first}")
    message(STATUS "Cache reuse: PASS")

    file(WRITE
        "${ALPHA_TOOLCHAIN_V2_CACHE}/${target}.path"
        "${first}\n")

    message(STATUS "TARGET ${target}: PASS")
endforeach()

message(STATUS "ALL RESOLVER V2 TESTS PASSED")
