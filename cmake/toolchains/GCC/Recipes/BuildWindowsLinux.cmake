cmake_minimum_required(VERSION 3.28...3.30)
if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS" OR NOT IS_ABSOLUTE "${WORK}" OR NOT JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "Run this recipe from the Linux target resolver under MSYS2")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/Canadian/Binutils.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Canadian/Compiler.cmake")
file(READ "${CMAKE_CURRENT_LIST_DIR}/../../Toolchains.v2.lock.json" lock)
string(JSON manifest GET "${lock}" packages windows-x86_64 linux-x86_64 manifest)
string(JSON target GET "${manifest}" target triple)
string(JSON version GET "${manifest}" version)
find_program(git NAMES git REQUIRED)
foreach(name IN ITEMS gcc binutils)
    set(${name} "${CMAKE_SOURCE_DIR}/external/submodules/others/${name}")
    string(JSON ${name}_id GET "${manifest}" sources "${name}")
    execute_process(COMMAND "${git}" -C "${${name}}" rev-parse HEAD
        OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT revision STREQUAL ${name}_id)
        message(FATAL_ERROR "Unexpected ${name} submodule revision: ${revision}")
    endif()
endforeach()
set(prefix "${WORK}/install")
set(host x86_64-w64-mingw32)
set(ALPHA_CANADIAN_LTO ON)
set(ENV{PATH} "${prefix}/bin:$ENV{PATH}")
set(common BUILD "${host}" HOST "${host}" TARGET "${target}" JOBS "${JOBS}"
    PREFIX "${prefix}" SYSROOT "${prefix}/${target}/sysroot")
set(environment "CC=/ucrt64/bin/gcc" "CXX=/ucrt64/bin/g++"
    "CFLAGS=-O2 -g0" "CXXFLAGS=-O2 -g0" "LDFLAGS=-static-libgcc -static-libstdc++")
if(NOT EXISTS "${WORK}/binutils-src")
    string(RANDOM LENGTH 8 token)
    alpha_windows_checkout_source("${binutils}" "${WORK}/binutils-${token}")
    file(RENAME "${WORK}/binutils-${token}" "${WORK}/binutils-src")
endif()
alpha_canadian_build_binutils(${common} WORK "${WORK}/binutils"
    SOURCE "${WORK}/binutils-src" SOURCE_ID "${binutils_id}" ENVIRONMENT ${environment})
# GCC appends /usr/include to the target sysroot at runtime. MSYS2 must
# leave this macro alone while translating the Windows build paths.
set(ENV{MSYS2_ARG_CONV_EXCL} "-DNATIVE_SYSTEM_HEADER_DIR=")
alpha_canadian_build_compiler(${common} WORK "${WORK}/gcc" VERSION "${version}"
    SOURCE "${gcc}" SOURCE_ID "${gcc_id}" HOST_DEPS /ucrt64
    TARGET_TOOLS "${prefix}" THREADS posix ENVIRONMENT ${environment})

include("${CMAKE_CURRENT_LIST_DIR}/../../../host-tools/Windows.cmake")
alpha_windows_stage_gnu_runtime("/ucrt64" "${prefix}" "${target}" "${version}")
