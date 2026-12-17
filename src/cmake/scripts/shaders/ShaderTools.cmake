cmake_minimum_required(VERSION 3.30)
if(NOT CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    message(FATAL_ERROR "Run this file directly with cmake -P")
endif()

set(ALPHA_SHADER_TOOLS_DIR "${CMAKE_CURRENT_BINARY_DIR}/build/shader-tools" CACHE PATH "Shader tools root")
set(ALPHA_SHADER_TOOLS_JOBS 3 CACHE STRING "Parallel jobs for the SPIRV-Cross build")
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
if(CMAKE_HOST_WIN32)
    set(package windows-x86_64.zip)
    set(archive slang.zip)
    set(hash 3866878c106ec82fae7cc2f5e000c588358c23f99f4a89032661085653ae2254)
    set(exe .exe)
else()
    set(package linux-x86_64-glibc-2.27.tar.gz)
    set(archive slang.tar.gz)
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
if(ALPHA_IF_MISSING AND EXISTS "${root}/bin/slangc${exe}" AND EXISTS "${root}/bin/spirv-cross${exe}")
    return()
endif()
fetch("${archive}"
    "https://github.com/shader-slang/slang/releases/download/v2026.24/slang-2026.24-${package}"
    "${hash}")
set(tag vulkan-sdk-1.4.321.0)
fetch(cross.tar.gz "https://codeload.github.com/KhronosGroup/SPIRV-Cross/tar.gz/refs/tags/${tag}"
    6037555620c27105bf1d4068a6eeb4b0d7953630d556a1ca9799dfe06fd2fb68)

file(ARCHIVE_EXTRACT INPUT "${root}/${archive}" DESTINATION "${root}")
file(ARCHIVE_EXTRACT INPUT "${root}/cross.tar.gz" DESTINATION "${root}")
execute_process(COMMAND "${root}/bin/slangc${exe}" -version COMMAND_ERROR_IS_FATAL ANY)

execute_process(COMMAND "${CMAKE_COMMAND}" -S "${root}/SPIRV-Cross-${tag}" -B "${root}/cross"
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=${root}/bin"
    -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF -DSPIRV_CROSS_SKIP_INSTALL=ON
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${root}/cross" --config Release
    --target spirv-cross --parallel "${ALPHA_SHADER_TOOLS_JOBS}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${root}/bin/spirv-cross${exe}" --revision COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Shader tools ready in ${root}/bin")
