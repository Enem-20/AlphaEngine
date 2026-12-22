include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../host-tools/Windows.cmake")

function(alpha_windows_msys output)
    cmake_parse_arguments(PARSE_ARGV 1 arg "UCRT64;ARCHIVE" "" "")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unknown MSYS2 option: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    set(root "${CMAKE_SOURCE_DIR}/build/tools/windows")
    if(ALPHA_MSYS2_ROOT)
        cmake_path(ABSOLUTE_PATH ALPHA_MSYS2_ROOT NORMALIZE OUTPUT_VARIABLE msys)
    elseif(NOT "$ENV{ALPHA_MSYS2_ROOT}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{ALPHA_MSYS2_ROOT}" msys)
    else()
        set(msys "${root}/msys64")
    endif()
    set(${output} "${msys}" PARENT_SCOPE)
    set(managed "${root}/msys64")
    if(msys STREQUAL managed)
        alpha_windows_unpack("${msys}" usr/bin/bash.exe
            "https://repo.msys2.org/distrib/x86_64/msys2-base-x86_64-20261216.tar.xz"
            4fc0648206189b7a97146dcd52ab305e26f64475910d7933f2e905d3d5c2b702 msys64)
        file(LOCK "${root}/pacman.lock" GUARD FUNCTION TIMEOUT 3600)
    endif()

    # LuaJIT requires only MSYS Make and standard shell utilities. Source builds
    # of GNU toolchains additionally need the native UCRT compiler and headers.
    set(required usr/bin/bash.exe usr/bin/make.exe usr/bin/cygpath.exe)
    set(packages make)
    if(arg_UCRT64)
        list(APPEND required usr/bin/cmake.exe usr/bin/git.exe
            usr/bin/flex.exe usr/bin/bison.exe usr/bin/patch.exe usr/bin/file.exe
            usr/bin/pacman.exe usr/bin/tar.exe ucrt64/lib/libz.a ucrt64/lib/libzstd.a
            ucrt64/bin/gcc.exe ucrt64/bin/g++.exe ucrt64/bin/ar.exe ucrt64/bin/windres.exe
            ucrt64/include/gmp.h ucrt64/include/mpfr.h ucrt64/include/mpc.h
            ucrt64/include/zstd.h ucrt64/include/zlib.h ucrt64/include/isl/ctx.h)
        list(APPEND packages base-devel cmake git libopenssl flex bison file tar patch texinfo)
        foreach(package IN ITEMS gcc binutils headers crt windows-default-manifest gmp mpfr mpc isl zlib zstd winpthreads)
            list(APPEND packages "mingw-w64-ucrt-x86_64-${package}")
        endforeach()
    endif()
    if(arg_ARCHIVE)
        list(APPEND required ucrt64/include/archive.h ucrt64/lib/libarchive.dll.a)
        list(APPEND packages mingw-w64-ucrt-x86_64-libarchive)
    endif()
    set(missing)
    foreach(file IN LISTS required)
        if(NOT EXISTS "${msys}/${file}")
            list(APPEND missing "${file}")
        endif()
    endforeach()
    if(NOT missing)
        return()
    endif()
    if(NOT msys STREQUAL managed OR ALPHA_TOOLCHAIN_OFFLINE)
        message(FATAL_ERROR "Missing tools in ${msys}: ${missing}. Required MSYS2 packages: ${packages}")
    endif()
    message(STATUS "Installing signed MSYS2 packages in ${msys}")
    set(shell "${CMAKE_COMMAND}" -E env "MSYSTEM=MSYS" "MSYS2_PATH_TYPE=minimal"
        "${msys}/usr/bin/bash.exe" --login -c)
    # The login shell initializes the official keyring. Core updates may
    # replace the runtime, so continue in a fresh process before installing.
    execute_process(COMMAND ${shell} "exec pacman --noconfirm -Syu" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND ${shell} [=[exec pacman --noconfirm --needed -Syu "$@"]=]
        alpha ${packages} COMMAND_ERROR_IS_FATAL ANY)
    foreach(file IN LISTS required)
        if(NOT EXISTS "${msys}/${file}")
            message(FATAL_ERROR "MSYS2 installation did not provide ${file}")
        endif()
    endforeach()
endfunction()
