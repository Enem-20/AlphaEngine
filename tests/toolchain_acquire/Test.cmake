cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.."
    ABSOLUTE)

set(ALPHA_TOOLCHAIN_V2_CACHE
    "${root}/build/validation/resolver-v2-cache"
    CACHE PATH "")

set(ALPHA_TOOLCHAIN_V2_PACKAGES
    "${root}/build/packages/v2-lto"
    CACHE PATH "")

set(ALPHA_TOOLCHAIN_V2_OFFLINE
    ON CACHE BOOL "" FORCE)

include("${root}/cmake/toolchains/Acquire.cmake")

foreach(target IN ITEMS
    linux-x86_64
    windows-x86_64
    ps1-mipsel
)
    alpha_acquire_prebuilt_toolchain(prefix "${target}")

    if(NOT prefix)
        message(FATAL_ERROR
            "Cannot acquire toolchain: ${target}")
    endif()

    alpha_get_prebuilt_drivers(
        "${prefix}"
        gcc
        gxx
    )

    alpha_manifest_get(
        expected "${prefix}/manifest.json" target triple)

    foreach(driver IN ITEMS "${gcc}" "${gxx}")
        execute_process(
            COMMAND "${driver}" -dumpmachine
            OUTPUT_VARIABLE actual
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(NOT actual STREQUAL expected)
            message(FATAL_ERROR
                "Unexpected target: ${actual}")
        endif()

        execute_process(
            COMMAND "${driver}" -dumpfullversion
            OUTPUT_VARIABLE version
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(NOT version STREQUAL "16.2.0")
            message(FATAL_ERROR
                "Unexpected GCC version: ${version}")
        endif()
    endforeach()

    message(STATUS "TARGET: ${target}")
    message(STATUS "ROOT: ${prefix}")
    message(STATUS "CC: ${gcc}")
    message(STATUS "CXX: ${gxx}")
    message(STATUS "PASS")
endforeach()

set(ALPHA_USE_PREBUILT_TOOLCHAINS OFF)

alpha_acquire_prebuilt_toolchain(disabled linux-x86_64)

if(disabled)
    message(FATAL_ERROR "Disabled prebuilt acquisition returned a root")
endif()

message(STATUS "ALL ACQUISITION TESTS PASSED")
