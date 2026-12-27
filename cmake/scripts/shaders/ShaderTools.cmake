cmake_minimum_required(VERSION 3.28...3.30)
if(NOT CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    message(FATAL_ERROR "Run this file directly with cmake -P")
endif()

set(ALPHA_SHADER_TOOLS_DIR "${CMAKE_CURRENT_BINARY_DIR}/build/shader-tools" CACHE PATH "Shader tools root")
include("${CMAKE_CURRENT_LIST_DIR}/../../toolchains/Parallel.cmake")
if(NOT DEFINED ALPHA_SHADER_TOOLS_JOBS)
    alpha_tool_jobs(ALPHA_SHADER_TOOLS_JOBS 1536)
endif()
if(NOT ALPHA_SHADER_TOOLS_DIR OR NOT ALPHA_SHADER_TOOLS_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "Expected a shader tools directory and a positive job count")
endif()
cmake_path(ABSOLUTE_PATH ALPHA_SHADER_TOOLS_DIR NORMALIZE OUTPUT_VARIABLE root)
if(EXISTS "${root}/.git" OR EXISTS "${root}/CMakeLists.txt" OR EXISTS "${root}/CMakeCache.txt")
    message(FATAL_ERROR "Select a dedicated ALPHA_SHADER_TOOLS_DIR instead of ${root}")
endif()

cmake_host_system_information(RESULT arch QUERY OS_PLATFORM)
string(TOLOWER "${arch}" arch)
if(NOT arch MATCHES "^(amd64|x86_64|x64)$" OR NOT (CMAKE_HOST_LINUX OR CMAKE_HOST_WIN32))
    message(FATAL_ERROR "No pinned Slang package for ${CMAKE_HOST_SYSTEM_NAME} ${arch}. Supply host tools manually.")
endif()
if(CMAKE_HOST_WIN32 OR ALPHA_HOST_CROSS_WINDOWS)
    set(package windows-x86_64.zip)
    set(hash 3866878c106ec82fae7cc2f5e000c588358c23f99f4a89032661085653ae2254)
    set(exe .exe)
else()
    set(package linux-x86_64-glibc-2.27.tar.gz)
    set(hash 4aa3dffeaa894160ea59ef0372437474b6ee835ea533cced15258a95c59892ab)
    set(exe "")
endif()

function(fetch name url sha256)
    set(path "${root}/${name}")
    if(EXISTS "${path}")
        file(SHA256 "${path}" actual)
        if(NOT actual STREQUAL sha256)
            message(FATAL_ERROR "Invalid SHA256 for ${path}. Replace the archive or remove it and rerun.")
        endif()
    else()
        message(STATUS "Downloading ${url}")
        file(DOWNLOAD "${url}" "${path}.part" EXPECTED_HASH "SHA256=${sha256}"
            TLS_VERIFY ON INACTIVITY_TIMEOUT 60 SHOW_PROGRESS)
        file(RENAME "${path}.part" "${path}")
    endif()
endfunction()

file(MAKE_DIRECTORY "${root}")
file(LOCK "${root}/setup.lock" TIMEOUT 600)
if(ALPHA_SHADER_HOST_IMPORT_DIR)
    include("${CMAKE_CURRENT_LIST_DIR}/ImportHostTools.cmake")
    alpha_import_host_tools("${root}" "${ALPHA_SHADER_HOST_IMPORT_DIR}")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../../host-tools/Acquire.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../host-tools/HostABI.cmake")
alpha_register_host_tool(NAME slangc EXECUTABLE slangc VERSION_ARGS -version
    VERSION_REGEX "2026[.]24([^0-9]|$)")
alpha_host_abi(host_abi)
if(ALPHA_HOST_CROSS_WINDOWS)
    find_program(launcher NAMES wine64 wine REQUIRED)
    set(host_abi "windows-x86_64-ucrt")
endif()
set(optional)
if(ALPHA_PORTABLE_SOURCE)
    set(optional OPTIONAL)
endif()
alpha_acquire_host_tool(slang_tool slangc PROVIDER PREBUILT PROVIDER_ARGS ${optional}
    CACHE_ROOT "${root}/host-cache" VERSION 2026.24 ABI "${host_abi}"
    URL "https://github.com/shader-slang/slang/releases/download/v2026.24/slang-2026.24-${package}"
    SHA256 "${hash}")
if(NOT slang_tool)
    include("${CMAKE_CURRENT_LIST_DIR}/../../host-tools/recipes/Slang.cmake")
    alpha_build_slang(slang_tool "${ALPHA_SHADER_SOURCE_CACHE}" "${root}/host-cache"
        "${ALPHA_SHADER_HOST_CC}" "${ALPHA_SHADER_HOST_CXX}" "${ALPHA_SHADER_TOOLS_JOBS}")
endif()
get_filename_component(slang_bin "${slang_tool}" DIRECTORY)
get_filename_component(slang_root "${slang_bin}" DIRECTORY)
file(COPY "${slang_root}/" DESTINATION "${root}" PATTERN "ready" EXCLUDE)
set(tag vulkan-sdk-1.4.321.0)
fetch(cross.tar.gz "https://codeload.github.com/KhronosGroup/SPIRV-Cross/tar.gz/refs/tags/${tag}"
    6037555620c27105bf1d4068a6eeb4b0d7953630d556a1ca9799dfe06fd2fb68)

file(ARCHIVE_EXTRACT INPUT "${root}/cross.tar.gz" DESTINATION "${root}")
execute_process(COMMAND ${launcher} "${root}/bin/slangc${exe}" -version COMMAND_ERROR_IS_FATAL ANY)

# Host compilers must never be inherited from the target toolchain.
if(NOT ALPHA_SHADER_HOST_CC)
    find_program(ALPHA_SHADER_HOST_CC NAMES gcc cc clang NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
endif()
if(NOT ALPHA_SHADER_HOST_CXX)
    find_program(ALPHA_SHADER_HOST_CXX NAMES g++ c++ clang++ NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
endif()
alpha_register_host_tool(NAME spirv-cross EXECUTABLE spirv-cross
    VERSION_ARGS --revision VERSION_REGEX ".+")
alpha_acquire_host_tool(cross_tool spirv-cross PROVIDER SOURCE PROVIDER_ARGS
    CACHE_ROOT "${root}/host-cache"
    SOURCE_DIR "${root}/SPIRV-Cross-${tag}"
    SOURCE_ID "sha256:6037555620c27105bf1d4068a6eeb4b0d7953630d556a1ca9799dfe06fd2fb68"
    VERSION "${tag}" ABI "${host_abi}"
    HOST_CC "${ALPHA_SHADER_HOST_CC}" HOST_CXX "${ALPHA_SHADER_HOST_CXX}"
    JOBS "${ALPHA_SHADER_TOOLS_JOBS}"
    CMAKE_ARGS -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF
        -DSPIRV_CROSS_SKIP_INSTALL=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON)
file(COPY_FILE "${cross_tool}" "${root}/bin/spirv-cross${exe}" ONLY_IF_DIFFERENT)
execute_process(COMMAND ${launcher} "${root}/bin/spirv-cross${exe}" --revision COMMAND_ERROR_IS_FATAL ANY)
set(ALPHA_SHADER_SOURCE_CACHE "${CMAKE_CURRENT_BINARY_DIR}/build/tools/sources" CACHE PATH "Shader source cache")
include("${CMAKE_CURRENT_LIST_DIR}/../../host-tools/recipes/Shaderc.cmake")
alpha_prepare_shaderc("${root}" "${ALPHA_SHADER_SOURCE_CACHE}" "${host_abi}"
    "${ALPHA_SHADER_HOST_CC}" "${ALPHA_SHADER_HOST_CXX}" "${ALPHA_SHADER_TOOLS_JOBS}")
message(STATUS "Shader tools ready in ${root}/bin")
