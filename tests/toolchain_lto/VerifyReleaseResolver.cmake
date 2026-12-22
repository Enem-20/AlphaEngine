cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

set(tools "${root}/cmake/toolchains")
set(packages "${root}/build/packages/v2-lto")

string(RANDOM LENGTH 12 token)

set(cache
    "${root}/build/validation/release-resolver-${token}")

set(ALPHA_TOOLCHAIN_V2_CACHE
    "${cache}"
    CACHE PATH "" FORCE)

set(ALPHA_TOOLCHAIN_V2_PACKAGES
    "${packages}"
    CACHE PATH "" FORCE)

set(ALPHA_TOOLCHAIN_V2_LOCK
    "${packages}/Toolchains.v2.lock.json"
    CACHE FILEPATH "" FORCE)

set(ALPHA_TOOLCHAIN_V2_OFFLINE
    ON CACHE BOOL "" FORCE)

set(ALPHA_TOOLCHAIN_V2_URL
    "" CACHE STRING "" FORCE)

set(ALPHA_USE_PREBUILT_TOOLCHAINS
    ON CACHE BOOL "" FORCE)

include("${tools}/Acquire.cmake")


alpha_toolchain_host_identity(
    host_os host_arch host_abi)

string(TOLOWER "${host_os}" host_os)

set(host "${host_os}-${host_arch}")

message(STATUS "HOST: ${host}")
message(STATUS "HOST ABI: ${host_abi}")
message(STATUS "Cache: ${cache}")

file(READ
    "${ALPHA_TOOLCHAIN_V2_LOCK}"
    lock_json)

foreach(target IN ITEMS
    linux-x86_64
    windows-x86_64
    ps1-mipsel
)

    message(STATUS "")
    message(STATUS "===== ACQUIRE ${target} =====")

    string(JSON expected_manifest GET
        "${lock_json}"
        packages "${host}" "${target}" manifest)

    set(expected_path
        "${cache}/${target}.expected.json")

    file(MAKE_DIRECTORY "${cache}")

    file(WRITE
        "${expected_path}"
        "${expected_manifest}")

    alpha_manifest_identity(
        expected_identity "${expected_path}")

    alpha_acquire_prebuilt_toolchain(
        first "${target}")

    if(NOT first)
        message(FATAL_ERROR
            "Cannot acquire ${target}")
    endif()

    set(manifest "${first}/manifest.json")

    alpha_manifest_identity(
        actual_identity "${manifest}")

    if(NOT actual_identity STREQUAL expected_identity)
        message(FATAL_ERROR
            "Unexpected compiler identity")
    endif()

    file(READ "${manifest}" actual_manifest)

    string(JSON equal EQUAL
        "${expected_manifest}"
        "${actual_manifest}")

    if(NOT equal)
        message(FATAL_ERROR
            "Installed manifest differs from lock")
    endif()

    alpha_manifest_get(
        lto "${manifest}" features lto)

    if(NOT lto)
        message(FATAL_ERROR
            "Legacy compiler selected")
    endif()

    alpha_get_prebuilt_drivers(
        "${first}" cc cxx)

    execute_process(
        COMMAND "${CMAKE_COMMAND}" -P
            "${tools}/Release.cmake" -- verify
            "${first}"
            --require-lto
        COMMAND_ERROR_IS_FATAL ANY
    )

    message(STATUS "First installation: PASS")
    message(STATUS "C compiler: ${cc}")
    message(STATUS "C++ compiler: ${cxx}")

    alpha_acquire_prebuilt_toolchain(
        second "${target}")

    if(NOT first STREQUAL second)
        message(FATAL_ERROR
            "Cache reuse failed")
    endif()

    file(WRITE
        "${cache}/${target}.path"
        "${first}\n")

    message(STATUS "Identity: ${actual_identity}")
    message(STATUS "Cache reuse: PASS")
    message(STATUS "TARGET ${target}: PASS")

endforeach()

file(WRITE
    "${root}/build/validation/release-resolver.path"
    "${cache}\n")

message(STATUS "")
message(STATUS "===== RELEASE RESOLVER: PASS =====")
