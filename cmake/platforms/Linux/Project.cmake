include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../../toolchains/GCC/Multiarch.cmake")
alpha_project_support(PROVIDER GCC TARGETS linux-x86_64 HOSTS linux-x86_64 windows-x86_64)

macro(alpha_linux_project_toolchain id)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND "${id}" STREQUAL "linux-x86_64")
        foreach(lang IN ITEMS C CXX)
            if(lang STREQUAL "C")
                set(driver "${alpha_managed_cc}")
            else()
                set(driver "${alpha_managed_cxx}")
            endif()

            if(CMAKE_${lang}_COMPILER
               AND NOT CMAKE_${lang}_COMPILER STREQUAL driver)
                message(FATAL_ERROR
                    "Managed compiler changed. Configure with --fresh.")
            endif()

            set(CMAKE_${lang}_COMPILER
                "${driver}"
                CACHE FILEPATH "Managed compiler" FORCE)
        endforeach()
        alpha_linux_multiarch()
    else()
        alpha_project_cross_desktop(linux "${id}")
    endif()
endmacro()

macro(alpha_linux_project_compiler id)
    alpha_target_get("${id}" TRIPLE triple)
    run_recipe("${name}" "${recipes}/BuildNative.cmake" "-DPREFIX=${root}" "-DSOURCE=${source}"
        "-DALPHA_TARGET_TRIPLE=${triple}"
        "-DALPHA_GCC_BUILD_JOBS=${jobs}" "-DALPHA_GCC_BOOTSTRAP=${ALPHA_GCC_BOOTSTRAP}")
endmacro()

macro(alpha_linux_project_canadian id)
    alpha_portable_sysroot("${downloads}")
    list(APPEND args "-DALPHA_TARGET_SYSROOT=${downloads}/sysroot")
    # Native packages may have no prefixed Binutils. GCC's
    # --with-build-time-tools requires these under <triple>/bin too.
    set(target_tools "${work}/target-tools")
    file(MAKE_DIRECTORY "${target_tools}/bin" "${target_tools}/${triple}/bin")
    foreach(tool IN ITEMS ar as ld nm ranlib objdump readelf)
        unset(program)
        find_program(program NAMES "${triple}-${tool}" "${tool}"
            HINTS "${input}/bin" "${input}/${triple}/bin" NO_CACHE REQUIRED)
        file(CREATE_LINK "${program}" "${target_tools}/bin/${triple}-${tool}" SYMBOLIC)
        file(CREATE_LINK "${program}" "${target_tools}/${triple}/bin/${tool}" SYMBOLIC)
    endforeach()
    run_recipe(linux-runtime "${recipes}/PortableRuntime.cmake" "-DNATIVE=${input}"
        "-DGCC=${source}/gcc" "-DSYSROOT=${downloads}/sysroot" "-DJOBS=${jobs}"
        "-DWORK=${work}/runtime" "-DVERSION=${gcc_version}" "-DTRIPLE=${triple}")
    list(APPEND args "-DALPHA_TARGET_STDLIB=${work}/runtime/install")
endmacro()

macro(alpha_linux_project_windows_archive id)
    file(WRITE "${root}/sysroot-exclusions.txt"
        "Chromium sysroot ${ALPHA_CHROMIUM_SYSROOT_SHA256}, filtered by ExtractLinuxSysroot.cpp\n")
endmacro()

# Use the same libc as the Windows-hosted compiler for portable Linux SDKs.
macro(alpha_linux_project_package_input id)
    if(CMAKE_HOST_LINUX AND host STREQUAL "windows-x86_64")
        alpha_target_get("${id}" TRIPLE triple)
        string(JSON digest GET "${package}" sha256)
        set(extract "${work}/sysroot-${digest}")
        set(relative "install/${triple}/sysroot")
        if(NOT IS_DIRECTORY "${extract}")
            file(ARCHIVE_EXTRACT INPUT "${path}" DESTINATION "${extract}.tmp" PATTERNS "${relative}")
            require_file("${extract}.tmp/${relative}/usr/include/stdio.h")
            file(RENAME "${extract}.tmp" "${extract}")
        endif()
        set(linux_sysroot "${extract}/${relative}")
    endif()
endmacro()

macro(alpha_linux_project_sdk_args id)
    if(CMAKE_HOST_LINUX AND NOT linux_sysroot)
        # Avoid reusing a build configured against a different sysroot.
        set(sdk_root "${work}/native-linux")
    endif()
    list(APPEND args "-DALPHA_PORTABLE_LINUX_SYSROOT=${linux_sysroot}")
endmacro()

macro(alpha_linux_project_host_package id)
    if(NOT "${id}" STREQUAL "${machine}")
        message(FATAL_ERROR "Native compiler requires a ${id} build machine")
    endif()
endmacro()

macro(alpha_linux_project_host_tools id)
    set(cc "${NATIVE}/bin/gcc")
    set(cxx "${NATIVE}/bin/g++")
    set(link "-static-libgcc -static-libstdc++")
endmacro()
