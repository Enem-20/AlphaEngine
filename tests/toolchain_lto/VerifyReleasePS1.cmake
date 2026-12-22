cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

include(
    "${root}/cmake/toolchains/GCC/Recipes/ValidateLinux.cmake")

set(T_TRIPLE mipsel-none-elf)
set(T_VERSION 16.2.0)
set(T_LTO TRUE)

set(prefix
    "${root}/build/tools/lto/release-staging/linux-ps1-stripped")

alpha_validate_gnu_linux("${prefix}" valid)

if(NOT valid)
    message(FATAL_ERROR "Release PS1 runtime validation failed")
endif()

message(STATUS "===== RELEASE PS1 RUNTIME: PASS =====")
