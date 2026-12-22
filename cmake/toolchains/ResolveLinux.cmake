include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Acquire.cmake")

# The Windows-hosted package contains its own Linux development sysroot.
# When it is unavailable we can bootstrap against Chromium's pinned Debian
# sysroot without requiring WSL, a Linux compiler or NTFS symlink privileges.
function(alpha_build_linux_on_windows out)
    set(${out} "" PARENT_SCOPE)
    set(tools "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(builder "${tools}/GCC/Recipes/BuildWindowsLinux.cmake")
    include("${tools}/sources/Portable.cmake")
    set(digest "${ALPHA_CHROMIUM_SYSROOT_SHA256}")
    file(READ "${tools}/Toolchains.v2.lock.json" lock)
    string(JSON manifest GET "${lock}" packages windows-x86_64 linux-x86_64 manifest)
    string(JSON triple GET "${manifest}" target triple)
    string(JSON version GET "${manifest}" version)
    string(JSON stream GET "${manifest}" features lto_compatibility)
    set(identity "${manifest}|${digest}")
    foreach(input IN ITEMS "${builder}" "${tools}/ExtractLinuxSysroot.cpp" "${tools}/../host-tools/Windows.cmake"
            "${tools}/GCC/Recipes/Canadian/Compiler.cmake" "${tools}/GCC/Recipes/Canadian/Binutils.cmake"
            "${tools}/GCC/Recipes/Canadian/gcc-16.2-real192.patch")
        file(SHA256 "${input}" hash)
        string(APPEND identity "|${hash}")
    endforeach()
    string(SHA256 key "${identity}")
    string(SUBSTRING "${key}" 0 12 id)
    set(work "${CMAKE_SOURCE_DIR}/build/tools/linux-${id}")
    set(root "${work}/install")
    set(sysroot "${root}/${triple}/sysroot")
    file(MAKE_DIRECTORY "${work}")
    file(LOCK "${work}/lock" GUARD FUNCTION TIMEOUT 7200)
    if(NOT EXISTS "${work}/ready")
        if(NOT ALPHA_TOOLCHAIN_AUTO_ACQUIRE OR NOT ALPHA_TOOLCHAIN_ALLOW_SOURCE)
            return()
        endif()
        include("${tools}/../scripts/WindowsMSYS.cmake")
        alpha_windows_msys(msys UCRT64 ARCHIVE)
        if(NOT EXISTS "${sysroot}/usr/include/stdio.h")
            set(archive "${work}/sysroot.tar.xz")
            if(NOT EXISTS "${archive}")
                if(ALPHA_TOOLCHAIN_OFFLINE)
                    message(FATAL_ERROR "Missing Linux sysroot in offline mode: ${archive}")
                endif()
                file(DOWNLOAD "https://commondatastorage.googleapis.com/chrome-linux-sysroot/${digest}"
                    "${archive}.part" TLS_VERIFY ON INACTIVITY_TIMEOUT 120 EXPECTED_HASH "SHA256=${digest}")
                file(RENAME "${archive}.part" "${archive}")
            endif()
            file(SHA256 "${archive}" actual)
            if(NOT actual STREQUAL digest)
                message(FATAL_ERROR "Linux sysroot checksum mismatch: ${archive}")
            endif()
            set(env "${CMAKE_COMMAND}" -E env --modify "PATH=path_list_prepend:${msys}/ucrt64/bin" --)
            execute_process(COMMAND ${env} "${msys}/ucrt64/bin/g++.exe" -std=c++20 -O2 -municode
                -fno-exceptions -fno-rtti "${tools}/ExtractLinuxSysroot.cpp" -larchive
                -o "${work}/extract.exe" COMMAND_ERROR_IS_FATAL ANY)
            execute_process(COMMAND ${env} "${work}/extract.exe" "${archive}" "${sysroot}"
                COMMAND_ERROR_IS_FATAL ANY)
        endif()
        alpha_get_build_jobs(jobs)
        message(STATUS "Building Windows-hosted Linux GCC ${version} with MSYS2")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env MSYSTEM=UCRT64
            "ALPHA_SOURCE=${CMAKE_SOURCE_DIR}" "ALPHA_WORK=${work}" "ALPHA_BUILDER=${builder}"
            "ALPHA_JOBS=${jobs}" "${msys}/usr/bin/bash.exe" --noprofile --norc -c [=[
                set -eu
                export PATH=/ucrt64/bin:/usr/bin:/bin
                cd "$(cygpath -u "$ALPHA_SOURCE")"
                exec /usr/bin/cmake -DWORK="$(cygpath -u "$ALPHA_WORK")" \
                    -DJOBS="$ALPHA_JOBS" -P "$(cygpath -u "$ALPHA_BUILDER")"
            ]=] COMMAND_ERROR_IS_FATAL ANY)
    endif()
    set(ALPHA_CANADIAN_LTO ON)
    alpha_canadian_validate("${root}" valid TARGET "${triple}" VERSION "${version}")
    if(NOT valid)
        message(FATAL_ERROR "Windows-hosted Linux GCC validation failed in ${root}")
    endif()
    file(WRITE "${work}/ready" "${key}\n")
    set(ALPHA_MANAGED_LTO_COMPATIBILITY "${stream}" CACHE INTERNAL "Built GCC LTO format")
    set(${out} "${root}" PARENT_SCOPE)
endfunction()

function(alpha_resolve_linux_toolchain out)
    set(root "${ALPHA_LINUX_TOOLCHAIN}")
    if(NOT root AND NOT "$ENV{ALPHA_LINUX_TOOLCHAIN}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{ALPHA_LINUX_TOOLCHAIN}" root)
    endif()
    if(NOT root AND CMAKE_HOST_WIN32)
        alpha_acquire_prebuilt_toolchain(root linux-x86_64)
        if(NOT root AND COMMAND alpha_get_build_jobs)
            alpha_build_linux_on_windows(root)
        endif()
    endif()
    set(${out} "${root}" PARENT_SCOPE)
endfunction()
