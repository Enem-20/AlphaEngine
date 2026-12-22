cmake_minimum_required(VERSION 3.30)

set(recipes
    "${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/GCC/Recipes/Canadian")

include("${recipes}/Environment.cmake")
include("${recipes}/Binutils.cmake")
include("${recipes}/Compiler.cmake")

foreach(callback IN ITEMS
    alpha_canadian_find_tool
    alpha_canadian_check_compiler
    alpha_canadian_environment
    alpha_canadian_build_binutils
    alpha_canadian_patch_gcc
    alpha_canadian_build_compiler
)
    if(NOT COMMAND "${callback}")
        message(FATAL_ERROR "Missing callback: ${callback}")
    endif()

    message(STATUS "Registered: ${callback}")
endforeach()

message(STATUS "ALL CANADIAN MODULE LOAD TESTS PASSED")

include("${recipes}/HostDependencies.cmake")
include("${recipes}/Runtime.cmake")

foreach(callback IN ITEMS
    alpha_canadian_validate_host_dependencies
    alpha_canadian_prepare_host_dependencies
    alpha_canadian_install_runtime
)
    if(NOT COMMAND "${callback}")
        message(FATAL_ERROR "Missing callback: ${callback}")
    endif()

    message(STATUS "Registered: ${callback}")
endforeach()

message(STATUS "ALL CANADIAN RUNTIME MODULE TESTS PASSED")

if(ALPHA_GCC_SOURCE)
    string(RANDOM LENGTH 12 token)
    set(work "${CMAKE_CURRENT_BINARY_DIR}/build/test-real192-${token}")
    set(patch "${recipes}/gcc-16.2-real192.patch")
    file(COPY
        "${ALPHA_GCC_SOURCE}/gcc/real.h"
        "${ALPHA_GCC_SOURCE}/gcc/data-streamer.cc"
        DESTINATION "${work}/original/gcc")
    alpha_canadian_patch_gcc(tree "${work}/original" "${work}/build" "${patch}")
    alpha_canadian_patch_gcc(cached "${work}/original" "${work}/build" "${patch}")
    if(NOT tree STREQUAL cached)
        message(FATAL_ERROR "Patched GCC source was not reused")
    endif()
    foreach(name IN ITEMS real.h data-streamer.cc)
        file(SHA256 "${ALPHA_GCC_SOURCE}/gcc/${name}" before)
        file(SHA256 "${work}/original/gcc/${name}" after)
        file(SHA256 "${tree}/gcc/${name}" patched)
        if(NOT before STREQUAL after OR patched STREQUAL before)
            message(FATAL_ERROR "Expected a private patched copy of ${name}")
        endif()
    endforeach()
    file(REMOVE_RECURSE "${work}")
    message(STATUS "Canadian GCC private source test passed")
endif()
