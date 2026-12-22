cmake_minimum_required(VERSION 3.28)

if(NOT CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|MSYS)$")
    message(FATAL_ERROR "Building MIPS GCC requires Linux or MSYS2")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../Capabilities.cmake")

foreach(field IN ITEMS
    ALPHA_INSTALL_PREFIX
    ALPHA_WORK_ROOT
    ALPHA_GCC_SOURCE
    ALPHA_GCC_SOURCE_ID
    ALPHA_BINUTILS_SOURCE
    ALPHA_BINUTILS_SOURCE_ID
)
    if(NOT DEFINED ${field} OR "${${field}}" STREQUAL "")
        message(FATAL_ERROR "Required: ${field}")
    endif()
endforeach()

if(NOT ALPHA_BUILD_JOBS)
    set(ALPHA_BUILD_JOBS 8)
endif()

if(NOT ALPHA_BUILD_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "Invalid job count")
endif()

set(target mipsel-none-elf)
if(ALPHA_TARGET_TRIPLE AND NOT ALPHA_TARGET_TRIPLE STREQUAL target)
    message(FATAL_ERROR "The PS1 compiler recipe requires ${target}, got ${ALPHA_TARGET_TRIPLE}")
endif()
set(version 16.2.0)

set(prefix "${ALPHA_INSTALL_PREFIX}")
set(work "${ALPHA_WORK_ROOT}")

foreach(path IN ITEMS
    "${prefix}"
    "${work}"
    "${ALPHA_GCC_SOURCE}"
    "${ALPHA_BINUTILS_SOURCE}"
    ${ALPHA_PS1_STDLIB} ${ALPHA_PS1_SDK}
)
    if(NOT IS_ABSOLUTE "${path}" OR path MATCHES "[ ;]")
        message(FATAL_ERROR "Invalid build path: ${path}")
    endif()
endforeach()

find_program(make_tool NAMES gmake make REQUIRED)
find_program(git_tool NAMES git REQUIRED)
find_program(bash_tool NAMES bash REQUIRED)
find_program(cc_tool NAMES gcc REQUIRED)
find_program(cxx_tool NAMES g++ REQUIRED)

function(check_revision source expected)
    execute_process(
        COMMAND "${git_tool}" -C "${source}" rev-parse HEAD
        OUTPUT_VARIABLE revision
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(NOT revision STREQUAL expected)
        message(FATAL_ERROR "Source revision mismatch: ${source}")
    endif()

    # MSYS builds use a private export of the verified index to normalize
    # line endings even if the Git for Windows checkout uses CRLF.
    set(diff_args)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
        set(diff_args --cached)
    endif()
    execute_process(
        COMMAND "${git_tool}" -C "${source}"
            diff ${diff_args} --quiet HEAD --
        RESULT_VARIABLE dirty
    )

    if(NOT dirty STREQUAL "0")
        message(FATAL_ERROR "Modified tracked sources: ${source}")
    endif()
endfunction()

check_revision(
    "${ALPHA_GCC_SOURCE}"
    "${ALPHA_GCC_SOURCE_ID}")

check_revision(
    "${ALPHA_BINUTILS_SOURCE}"
    "${ALPHA_BINUTILS_SOURCE_ID}")

file(READ "${ALPHA_GCC_SOURCE}/gcc/BASE-VER" actual_version)
string(STRIP "${actual_version}" actual_version)

if(NOT actual_version STREQUAL version)
    message(FATAL_ERROR "Unexpected GCC version: ${actual_version}")
endif()

set(exe "")
set(plugin_name liblto_plugin.so)
set(host_args)
set(gcc_host_args)
set(host_env)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    set(exe ".exe")
    set(plugin_name liblto_plugin.dll)
    set(host_libc "windows-ucrt64")
    set(host_args --build=x86_64-w64-mingw32 --host=x86_64-w64-mingw32)
    set(gcc_host_args --with-gmp=/ucrt64 --with-mpfr=/ucrt64 --with-mpc=/ucrt64
        --with-zstd=/ucrt64 --disable-win32-registry --disable-plugin)
    set(host_env "LDFLAGS=-static-libgcc -static-libstdc++")
else()
    execute_process(
        COMMAND getconf GNU_LIBC_VERSION
        OUTPUT_VARIABLE host_libc
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()

execute_process(
    COMMAND "${cc_tool}" --version
    OUTPUT_VARIABLE build_compiler
    COMMAND_ERROR_IS_FATAL ANY
)

file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" recipe_hash)

string(SHA256 key
    "ps1-lto-v2|${recipe_hash}|${ALPHA_GCC_SOURCE_ID}|${ALPHA_BINUTILS_SOURCE_ID}|${host_libc}|${build_compiler}|${prefix}")

file(MAKE_DIRECTORY "${work}")

file(LOCK "${work}/lock"
    GUARD PROCESS
    TIMEOUT 7200)

if(EXISTS "${work}/configuration")
    file(READ "${work}/configuration" previous)

    if(NOT previous STREQUAL key)
        message(FATAL_ERROR
            "Build configuration changed. Use a new work directory.")
    endif()
elseif(EXISTS "${prefix}")
    message(FATAL_ERROR
        "Install prefix already exists without build provenance")
endif()

file(WRITE "${work}/configuration" "${key}")

file(MAKE_DIRECTORY
    "${prefix}"
    "${work}/binutils"
    "${work}/gcc"
    "${work}/logs")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    # Restore LF checkout for GNU configure scripts, then apply the same
    # canonical LTO encoding as the packaged Windows-hosted compiler.
    include("${CMAKE_CURRENT_LIST_DIR}/Canadian/Compiler.cmake")
    if(NOT EXISTS "${work}/binutils-source")
        string(RANDOM LENGTH 12 token)
        set(stage "${work}/binutils-${token}")
        alpha_windows_checkout_source("${ALPHA_BINUTILS_SOURCE}" "${stage}")
        file(RENAME "${stage}" "${work}/binutils-source")
    endif()
    set(ALPHA_BINUTILS_SOURCE "${work}/binutils-source")
    alpha_canadian_patch_gcc(ALPHA_GCC_SOURCE "${ALPHA_GCC_SOURCE}" "${work}"
        "${CMAKE_CURRENT_LIST_DIR}/Canadian/gcc-16.2-real192.patch")
    list(APPEND host_env "GIT_CEILING_DIRECTORIES=${work}")
endif()

function(run_step name directory)

    set(log "${work}/logs/${name}.log")

    message(STATUS "${name}: ${log}")

    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
            --unset=LD_LIBRARY_PATH
            --unset=GCC_EXEC_PREFIX
            --unset=COMPILER_PATH
            --unset=LIBRARY_PATH
            --unset=CPATH
            --unset=CPLUS_INCLUDE_PATH
            --unset=LDFLAGS
            "CFLAGS=-O2 -g0"
            "CXXFLAGS=-O2 -g0"
            ${host_env}
            "CC=${cc_tool}"
            "CXX=${cxx_tool}"
            "PATH=${prefix}/bin:$ENV{PATH}"
            ${ARGN}
        WORKING_DIRECTORY "${directory}"
        OUTPUT_FILE "${log}"
        ERROR_FILE "${log}"
        RESULT_VARIABLE status
    )

    if(NOT status STREQUAL "0")
        file(SIZE "${log}" size)

        set(offset 0)

        if(size GREATER 10000)
            math(EXPR offset "${size} - 10000")
        endif()

        file(READ "${log}" tail OFFSET ${offset})

        message(FATAL_ERROR
            "${name} failed: ${status}\n${tail}")
    endif()

endfunction()

if(NOT EXISTS "${work}/binutils/configured")

    run_step(binutils-configure "${work}/binutils"
        "${bash_tool}"
        "${ALPHA_BINUTILS_SOURCE}/configure"
        ${host_args}
        "--target=${target}"
        "--prefix=${prefix}"
        --enable-plugins
        --enable-static
        --disable-shared
        --disable-nls
        --disable-werror
        --disable-gdb
        --disable-gdbserver
        --disable-sim
        --disable-gprofng
        --disable-gold
        --without-guile
        --without-python
        --without-zstd
    )

    file(TOUCH "${work}/binutils/configured")

endif()

if(NOT EXISTS "${work}/binutils/installed")

    run_step(binutils-build "${work}/binutils"
        "${make_tool}" "-j${ALPHA_BUILD_JOBS}")

    run_step(binutils-install "${work}/binutils"
        "${make_tool}" -j1 install)

    file(TOUCH "${work}/binutils/installed")

endif()

if(NOT EXISTS "${work}/gcc/configured")
    set(gcc_configure "${ALPHA_GCC_SOURCE}/configure")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
        # Keep the source root absolute for the separate libstdc++ build.
        file(RELATIVE_PATH gcc_configure "${work}/gcc" "${gcc_configure}")
    endif()
    run_step(gcc-configure "${work}/gcc"
        "${bash_tool}"
        "${gcc_configure}"
        ${host_args} ${gcc_host_args}
        "--target=${target}"
        "--prefix=${prefix}"
        "--with-build-time-tools=${prefix}/${target}/bin"
        --with-gnu-as
        --with-gnu-ld
        --with-newlib
        --without-headers
        --with-arch=r3000
        --with-tune=r3000
        --with-abi=32
        --with-float=soft
        --enable-languages=c,c++,lto
        --enable-lto
        --enable-linker-plugin
        --enable-checking=release
        --disable-bootstrap
        --disable-multilib
        --disable-shared
        --disable-threads
        --disable-nls
        --disable-werror
        --disable-libssp
        --disable-libquadmath
        --disable-libatomic
        --disable-libgomp
        --disable-libsanitizer
        --disable-libitm
        --disable-libvtv
        --disable-libstdcxx
        --disable-libcc1
        --disable-analyzer
        --disable-fixincludes
        --without-isl
    )

    file(TOUCH "${work}/gcc/configured")

endif()

if(NOT EXISTS "${work}/gcc/installed")

    run_step(gcc-plugin "${work}/gcc"
        "${make_tool}"
        "-j${ALPHA_BUILD_JOBS}"
        all-lto-plugin)

    run_step(gcc-configure-host "${work}/gcc"
        "${make_tool}" "-j${ALPHA_BUILD_JOBS}" configure-gcc)

    file(STRINGS
        "${work}/gcc/gcc/auto-host.h"
        plugin_definition
        REGEX "^#define HAVE_LTO_PLUGIN 2$")

    file(STRINGS
        "${work}/gcc/gcc/auto-host.h"
        zstd_definition
        REGEX "^#define HAVE_ZSTD_H 1$")

    if(NOT plugin_definition OR NOT zstd_definition)
        message(FATAL_ERROR
            "GCC configured without required LTO/Zstd support")
    endif()

    run_step(gcc-build "${work}/gcc"
        "${make_tool}"
        "-j${ALPHA_BUILD_JOBS}"
        all-gcc)

    run_step(gcc-install "${work}/gcc"
        "${make_tool}" -j1 install-gcc install-lto-plugin)

    file(TOUCH "${work}/gcc/installed")

endif()

if(NOT EXISTS "${work}/gcc/libgcc-installed" OR
   NOT EXISTS "${prefix}/lib/gcc/${target}/${version}/libgcc.a")

    run_step(libgcc-build "${work}/gcc"
        "${make_tool}"
        "-j${ALPHA_BUILD_JOBS}"
        all-target-libgcc)

    run_step(libgcc-install "${work}/gcc"
        "${make_tool}"
        -j1
        install-target-libgcc)

    if(NOT EXISTS "${prefix}/lib/gcc/${target}/${version}/libgcc.a")
        message(FATAL_ERROR "Target libgcc.a was not installed")
    endif()

    file(TOUCH "${work}/gcc/libgcc-installed")

endif()

set(plugin
    "${prefix}/libexec/gcc/${target}/${version}/${plugin_name}")

if(NOT EXISTS "${plugin}")
    message(FATAL_ERROR "Missing LTO plugin: ${plugin}")
endif()

foreach(directory IN ITEMS
    "${prefix}/lib/gcc/${target}/${version}"
    "${prefix}/lib/bfd-plugins"
)
    file(MAKE_DIRECTORY "${directory}")

    file(RELATIVE_PATH relative "${directory}" "${plugin}")

    set(link "${directory}/${plugin_name}")
    if(exe)
        file(COPY_FILE "${plugin}" "${link}" ONLY_IF_DIFFERENT)
        continue()
    endif()

    if(IS_SYMLINK "${link}")
        file(REMOVE "${link}")
    elseif(EXISTS "${link}")
        file(SHA256 "${link}" existing_hash)
        file(SHA256 "${plugin}" plugin_hash)

        if(NOT existing_hash STREQUAL plugin_hash)
            message(FATAL_ERROR "Conflicting LTO plugin: ${link}")
        endif()

        continue()
    endif()

    file(CREATE_LINK "${relative}" "${link}" SYMBOLIC)

endforeach()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    include("${CMAKE_CURRENT_LIST_DIR}/../../../host-tools/Windows.cmake")
    alpha_windows_stage_gnu_runtime("/ucrt64" "${prefix}" "${target}" "${version}")
endif()

# Packaging can provide an existing runtime. Bootstrap builds it below.
set(compiler "${prefix}/bin/${target}-g++${exe}")
if(ALPHA_PS1_STDLIB)
    file(COPY
        "${ALPHA_PS1_STDLIB}/include"
        "${ALPHA_PS1_STDLIB}/lib"
        DESTINATION "${prefix}/runtime"
        USE_SOURCE_PERMISSIONS)
elseif(ALPHA_PS1_SDK)
    block()
        set(root "${work}")
        set(stdlib "${prefix}/runtime")
        set(ps1_root "${ALPHA_PS1_SDK}")
        set(ALPHA_PS1_GCC_JOBS "${ALPHA_BUILD_JOBS}")
        include("${CMAKE_CURRENT_LIST_DIR}/../../../scripts/BuildPlayStationStdlib.cmake")
    endblock()
else()
    message(FATAL_ERROR "Provide ALPHA_PS1_SDK to build the PS1 STL, or ALPHA_PS1_STDLIB to import it")
endif()

foreach(path IN ITEMS lib/libstdc++.a lib/libsupc++.a "include/c++/${version}/meta"
        "include/c++/${version}/${target}/bits/c++config.h")
    if(NOT EXISTS "${prefix}/runtime/${path}")
        message(FATAL_ERROR "Missing PS1 runtime: ${path}")
    endif()
endforeach()

foreach(mode IN ITEMS SLIM FAT FAT-NOLTO)

    alpha_gcc_probe_lto(valid
        COMPILER "${compiler}"
        WORK "${work}/validation/${mode}"
        MODE "${mode}"
    )

    if(NOT valid)
        message(FATAL_ERROR "PS1 LTO validation failed: ${mode}")
    endif()

endforeach()

file(WRITE "${work}/ready" "${key}\n")

message(STATUS "HOST ABI: ${host_libc}")
message(STATUS "Compiler: ${compiler}")
message(STATUS "===== PS1 LTO TOOLCHAIN: PASS =====")
