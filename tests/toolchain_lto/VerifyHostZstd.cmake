cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

include(
    "${root}/cmake/toolchains/GCC/Recipes/Canadian/Zstd.cmake")

set(host x86_64-w64-mingw32)

set(host_root
    "$ENV{HOME}/.cache/alphaengine/toolchains/v2/63e3e3a3925a5c587690bfceeb2294e810d233e31eab84ff977d5c18cac8026d/install")

set(source
    "${root}/build/tools/lto/sources/zstd-1.5.7")

set(work
    "${root}/build/validation/host-zstd")

find_program(git_tool NAMES git REQUIRED)

execute_process(
    COMMAND "${git_tool}" -C "${source}" rev-parse HEAD
    OUTPUT_VARIABLE revision
    OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY
)

alpha_canadian_prepare_zstd(
    HOST "${host}"
    HOST_ROOT "${host_root}"
    PREFIX "${work}/install"
    WORK "${work}/build"
    SOURCE "${source}"
    SOURCE_ID "${revision}"
    JOBS 8
)

alpha_canadian_validate_zstd(
    "${work}/install"
    "${host_root}"
    "${host}"
    valid
)

if(NOT valid)
    message(FATAL_ERROR "Zstd validation failed")
endif()

message(STATUS "===== HOST ZSTD TEST: PASS =====")
