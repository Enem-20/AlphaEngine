cmake_minimum_required(VERSION 3.30)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/host-tools/Registry.cmake")

alpha_register_host_tool(
    NAME cmake
    EXECUTABLE cmake
    VERSION_ARGS --version
    VERSION_REGEX "cmake version ([0-9]+[.][0-9]+[.][0-9]+)"
    MIN_VERSION 3.30
)

get_filename_component(bin "${CMAKE_COMMAND}" DIRECTORY)
get_filename_component(root "${bin}" DIRECTORY)

alpha_resolve_host_tool(tool cmake ROOT "${root}")

if(NOT EXISTS "${tool}")
    message(FATAL_ERROR "Bundled resolution failed")
endif()

message(STATUS "Bundled CMake: ${tool}")

alpha_resolve_host_tool(system_tool cmake ALLOW_SYSTEM)

if(NOT EXISTS "${system_tool}")
    message(FATAL_ERROR "System resolution failed")
endif()

message(STATUS "System CMake: ${system_tool}")
message(STATUS "Current CMake version: ${CMAKE_VERSION}")
message(STATUS "Host tool registry test passed")
