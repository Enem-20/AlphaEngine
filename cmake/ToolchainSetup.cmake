include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/toolchains/BuildContext.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/toolchains/Existing.cmake")

# ============================================================
# Configuration
# ============================================================

string(TOLOWER
    "${CMAKE_HOST_SYSTEM_NAME}"
    ALPHA_HOST_PLATFORM
)

string(TOLOWER
    "${CMAKE_HOST_SYSTEM_PROCESSOR}"
    ALPHA_HOST_ARCH
)

if(NOT ALPHA_HOST_ARCH)
    cmake_host_system_information(RESULT ALPHA_HOST_ARCH QUERY OS_PLATFORM)
    string(TOLOWER "${ALPHA_HOST_ARCH}" ALPHA_HOST_ARCH)
endif()

if(ALPHA_HOST_ARCH STREQUAL "amd64")
    set(ALPHA_HOST_ARCH "x86_64")
endif()

set(ALPHA_EXTERNAL_SUBMODULES
    "${CMAKE_SOURCE_DIR}/external/submodules"
)

set(ALPHA_GCC_VERSION
    "16.2"
    CACHE STRING
    "GCC toolchain directory version"
)

set(ALPHA_GCC_SOURCE_DIR
    "${ALPHA_EXTERNAL_SUBMODULES}/others/gcc"
)

set(ALPHA_GCC_CACHE_DIR
    "${CMAKE_SOURCE_DIR}/build/tools/${ALPHA_HOST_PLATFORM}-${ALPHA_HOST_ARCH}/gcc-${ALPHA_GCC_VERSION}"
)

set(ALPHA_GCC_BUILD_DIR
    "${ALPHA_GCC_CACHE_DIR}/build"
)

set(ALPHA_GCC_INSTALL_DIR
    "${ALPHA_GCC_CACHE_DIR}/install"
)

set(ALPHA_GCC_DEPLOY_DIR
    "external/preloaded/toolchains/gcc-${ALPHA_GCC_VERSION}"
)

set(ALPHA_GCC_INSTALL_STAMP
    "${ALPHA_GCC_INSTALL_DIR}/.alpha-installed"
)

set(ALPHA_GCC_BUILD_JOBS
    0
    CACHE STRING
    "Parallel GCC build jobs; 0 means automatic"
)

set(ALPHA_MSYS2_ROOT
    ""
    CACHE PATH
    "MSYS2 installation directory"
)

option(
    ALPHA_INSTALL_SYSTEM_DEPENDENCIES
    "Automatically install missing system dependencies"
    ON
)

option(
    ALPHA_GCC_FORCE_REBUILD
    "Force GCC toolchain rebuild"
    OFF
)

# ============================================================
# Process execution
# ============================================================

function(alpha_execute)
    cmake_parse_arguments(
        ARG
        ""
        "NAME;WORKING_DIRECTORY"
        "COMMAND"
        ${ARGN}
    )

    if(NOT ARG_COMMAND)
        message(FATAL_ERROR
            "alpha_execute: command is empty"
        )
    endif()

    message(STATUS "${ARG_NAME}...")

    execute_process(
        COMMAND ${ARG_COMMAND}
        WORKING_DIRECTORY "${ARG_WORKING_DIRECTORY}"
        RESULT_VARIABLE RESULT
    )

    if(NOT RESULT STREQUAL "0")
        list(GET ARG_COMMAND 0 executable)
        if(executable STREQUAL ALPHA_PKEXEC_EXECUTABLE AND RESULT MATCHES "^(126|127)$")
            message(FATAL_ERROR
                "${ARG_NAME}: authorization cancelled or unavailable.\n"
                "Retry in an interactive terminal or use the AlphaEditor build task in VS Code (Ctrl+Shift+B).")
        endif()
        message(FATAL_ERROR
            "${ARG_NAME} failed: ${RESULT}\n"
            "Working directory: ${ARG_WORKING_DIRECTORY}\n"
            "Command: ${ARG_COMMAND}"
        )
    endif()

    message(STATUS "${ARG_NAME}: success")
endfunction()

# ============================================================
# Host programs
# ============================================================

function(alpha_find_host_program OUTPUT_VARIABLE)
    find_program(
        ${OUTPUT_VARIABLE}
        NAMES ${ARGN}
        NO_CMAKE_FIND_ROOT_PATH
    )

    set(
        ${OUTPUT_VARIABLE}
        "${${OUTPUT_VARIABLE}}"
        PARENT_SCOPE
    )
endfunction()

# ============================================================
# CPU count
# ============================================================

function(alpha_get_build_jobs OUTPUT_VARIABLE)
    set(JOBS "${ALPHA_GCC_BUILD_JOBS}")

    if(NOT JOBS MATCHES "^[0-9]+$")
        message(FATAL_ERROR "ALPHA_GCC_BUILD_JOBS must be a non-negative integer")
    endif()
    if(JOBS LESS 1)
        alpha_toolchain_build_jobs(JOBS)
    endif()
    set(${OUTPUT_VARIABLE} "${JOBS}" PARENT_SCOPE)
endfunction()

# ============================================================
# Bootstrap configuration
# ============================================================

function(alpha_get_bootstrap_option OUTPUT_VARIABLE)
    if(ALPHA_GCC_BOOTSTRAP)
        set(
            ${OUTPUT_VARIABLE}
            "--enable-bootstrap"
            PARENT_SCOPE
        )
    else()
        set(
            ${OUTPUT_VARIABLE}
            "--disable-bootstrap"
            PARENT_SCOPE
        )
    endif()
endfunction()

# ============================================================
# GCC source validation
# ============================================================

function(alpha_prerequisites)
    if(NOT EXISTS "${ALPHA_GCC_SOURCE_DIR}/configure")
        message(FATAL_ERROR
            "GCC source directory is not initialized.\n"
            "Source: ${ALPHA_GCC_SOURCE_DIR}\n"
            "Run: git submodule update --init --recursive"
        )
    endif()

    message(STATUS
        "GCC source: ${ALPHA_GCC_SOURCE_DIR}"
    )
endfunction()

# ============================================================
# GCC revision and configuration fingerprint
# ============================================================

function(alpha_get_toolchain_fingerprint OUTPUT_VARIABLE)
    alpha_find_host_program(
        ALPHA_GIT_EXECUTABLE
        git
    )

    if(NOT ALPHA_GIT_EXECUTABLE)
        message(FATAL_ERROR
            "Git is required to determine GCC revision"
        )
    endif()

    execute_process(
        COMMAND
            "${ALPHA_GIT_EXECUTABLE}"
            -C "${ALPHA_GCC_SOURCE_DIR}"
            rev-parse HEAD
        RESULT_VARIABLE GIT_RESULT
        OUTPUT_VARIABLE GCC_REVISION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )

    if(NOT GIT_RESULT STREQUAL "0")
        message(FATAL_ERROR
            "Cannot determine GCC source revision"
        )
    endif()

    string(CONCAT CONFIGURATION
        "revision=${GCC_REVISION}\n"
        "platform=${ALPHA_HOST_PLATFORM}\n"
        "architecture=${ALPHA_HOST_ARCH}\n"
        "version=${ALPHA_GCC_VERSION}\n"
        "bootstrap=${ALPHA_GCC_BOOTSTRAP}\n"
        "languages=c,c++\n"
        "multilib=disabled\n"
        "schema=1\n"
    )

    if(CMAKE_HOST_WIN32)
        string(APPEND CONFIGURATION "lto=real192-v1\n")
    endif()

    string(SHA256 FINGERPRINT "${CONFIGURATION}")

    set(
        ${OUTPUT_VARIABLE}
        "${FINGERPRINT}"
        PARENT_SCOPE
    )
endfunction()

# One stage is sufficient with the host C++ compiler. Detect older
# three-stage builds by their fingerprint, including interrupted builds.
function(alpha_default_bootstrap out)
    foreach(stamp IN ITEMS "${ALPHA_GCC_INSTALL_STAMP}" "${ALPHA_GCC_BUILD_DIR}/.alpha-build-config")
        if(EXISTS "${stamp}" AND EXISTS "${ALPHA_GCC_SOURCE_DIR}/.git")
            file(STRINGS "${stamp}" current LIMIT_COUNT 1)
            set(ALPHA_GCC_BOOTSTRAP ON)
            alpha_get_toolchain_fingerprint(three_stage)
            if(current STREQUAL three_stage)
                set(${out} ON PARENT_SCOPE)
                return()
            endif()
        endif()
    endforeach()
    set(${out} OFF PARENT_SCOPE)
endfunction()

# ============================================================
# Compiler paths
# ============================================================

function(alpha_get_compiler_paths GCC_OUTPUT GXX_OUTPUT)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(SUFFIX ".exe")
    else()
        set(SUFFIX "")
    endif()

    set(
        ${GCC_OUTPUT}
        "${ALPHA_GCC_INSTALL_DIR}/bin/gcc${SUFFIX}"
        PARENT_SCOPE
    )

    set(
        ${GXX_OUTPUT}
        "${ALPHA_GCC_INSTALL_DIR}/bin/g++${SUFFIX}"
        PARENT_SCOPE
    )
endfunction()

# ============================================================
# Cached toolchain validation
# ============================================================

function(alpha_check_cached_toolchain OUTPUT_VARIABLE)
    set(${OUTPUT_VARIABLE} FALSE PARENT_SCOPE)

    if(ALPHA_GCC_FORCE_REBUILD)
        return()
    endif()

    alpha_get_compiler_paths(
        GCC_EXECUTABLE
        GXX_EXECUTABLE
    )

    if(NOT EXISTS "${GCC_EXECUTABLE}"
        OR NOT EXISTS "${GXX_EXECUTABLE}"
        OR NOT EXISTS "${ALPHA_GCC_INSTALL_STAMP}")
        return()
    endif()

    alpha_get_toolchain_fingerprint(
        EXPECTED_FINGERPRINT
    )

    file(READ
        "${ALPHA_GCC_INSTALL_STAMP}"
        INSTALLED_FINGERPRINT
    )

    string(STRIP
        "${INSTALLED_FINGERPRINT}"
        INSTALLED_FINGERPRINT
    )

    if(NOT INSTALLED_FINGERPRINT
        STREQUAL EXPECTED_FINGERPRINT)

        message(STATUS
            "GCC revision or configuration changed"
        )

        return()
    endif()

    execute_process(
        COMMAND
            "${GXX_EXECUTABLE}"
            -dumpfullversion
            -dumpversion
        RESULT_VARIABLE VERSION_RESULT
        OUTPUT_VARIABLE GCC_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )

    if(NOT VERSION_RESULT STREQUAL "0")
        message(STATUS
            "Cached GCC executable is invalid"
        )
        return()
    endif()

    message(STATUS
        "Using cached GCC ${GCC_VERSION}"
    )

    message(STATUS
        "Toolchain: ${ALPHA_GCC_INSTALL_DIR}"
    )

    set(${OUTPUT_VARIABLE} TRUE PARENT_SCOPE)
endfunction()

# ============================================================
# Build directory preparation
# ============================================================

function(alpha_prepare_build_directory)
    alpha_get_toolchain_fingerprint(
        CURRENT_FINGERPRINT
    )

    set(BUILD_STAMP
        "${ALPHA_GCC_BUILD_DIR}/.alpha-build-config"
    )

    set(CLEAN_BUILD FALSE)

    if(ALPHA_GCC_FORCE_REBUILD)
        set(CLEAN_BUILD TRUE)

    elseif(EXISTS "${BUILD_STAMP}")
        file(READ
            "${BUILD_STAMP}"
            BUILD_FINGERPRINT
        )

        string(STRIP
            "${BUILD_FINGERPRINT}"
            BUILD_FINGERPRINT
        )

        if(NOT BUILD_FINGERPRINT
            STREQUAL CURRENT_FINGERPRINT)

            set(CLEAN_BUILD TRUE)
        endif()

    elseif(EXISTS "${ALPHA_GCC_BUILD_DIR}" OR EXISTS "${ALPHA_GCC_INSTALL_DIR}")
        set(CLEAN_BUILD TRUE)
    endif()

    if(CLEAN_BUILD)
        # Keep previous installations recoverable if a rebuild fails.
        string(RANDOM LENGTH 12 token)
        set(previous "${ALPHA_GCC_CACHE_DIR}/previous-${token}")
        message(STATUS "Moving previous GCC build and installation to ${previous}")
        file(MAKE_DIRECTORY "${previous}")
        foreach(dir IN ITEMS build install)
            if(EXISTS "${ALPHA_GCC_CACHE_DIR}/${dir}")
                file(RENAME "${ALPHA_GCC_CACHE_DIR}/${dir}" "${previous}/${dir}")
            endif()
        endforeach()
    endif()

    file(MAKE_DIRECTORY
        "${ALPHA_GCC_BUILD_DIR}"
        "${ALPHA_GCC_INSTALL_DIR}"
    )

    file(WRITE
        "${BUILD_STAMP}"
        "${CURRENT_FINGERPRINT}\n"
    )
endfunction()

# ============================================================
# Administrative privileges: Linux
# ============================================================

function(alpha_get_privilege_command OUTPUT_VARIABLE)
    execute_process(
        COMMAND id -u
        RESULT_VARIABLE ID_RESULT
        OUTPUT_VARIABLE USER_ID
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )

    if(NOT ID_RESULT STREQUAL "0")
        message(FATAL_ERROR
            "Cannot determine current user ID"
        )
    endif()

    if(USER_ID STREQUAL "0")
        set(${OUTPUT_VARIABLE} "" PARENT_SCOPE)
        return()
    endif()

    alpha_find_host_program(
        ALPHA_SUDO_EXECUTABLE
        sudo
    )

    alpha_find_host_program(
        ALPHA_PKEXEC_EXECUTABLE
        pkexec
    )

    if(ALPHA_SUDO_EXECUTABLE)
        execute_process(
            COMMAND
                "${ALPHA_SUDO_EXECUTABLE}"
                -n -v
            RESULT_VARIABLE SUDO_RESULT
            OUTPUT_QUIET
            ERROR_QUIET
        )

        if(SUDO_RESULT STREQUAL "0")
            set(
                ${OUTPUT_VARIABLE}
                "${ALPHA_SUDO_EXECUTABLE}" -n
                PARENT_SCOPE
            )
            return()
        endif()
    endif()

    execute_process(COMMAND test -t 0 RESULT_VARIABLE terminal ERROR_QUIET)
    if(ALPHA_SUDO_EXECUTABLE AND NOT terminal STREQUAL "0" AND
       (NOT ALPHA_PKEXEC_EXECUTABLE OR ("$ENV{DISPLAY}" STREQUAL "" AND "$ENV{WAYLAND_DISPLAY}" STREQUAL "")))
        execute_process(COMMAND test -t 0 INPUT_FILE /dev/tty RESULT_VARIABLE terminal ERROR_QUIET)
    endif()
    if(ALPHA_SUDO_EXECUTABLE AND terminal STREQUAL "0")
        set(${OUTPUT_VARIABLE} "${ALPHA_SUDO_EXECUTABLE}" PARENT_SCOPE)
        return()
    endif()

    if(ALPHA_PKEXEC_EXECUTABLE)
        set(command "${ALPHA_PKEXEC_EXECUTABLE}")
        if(NOT terminal STREQUAL "0")
            list(APPEND command --disable-internal-agent)
        endif()
        set(${OUTPUT_VARIABLE} ${command} PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "Cannot acquire administrative privileges.\n"
        "Run the build in an interactive terminal with sudo available or enable Polkit."
    )
endfunction()

# ============================================================
# Dependency installation policy
# ============================================================

function(alpha_check_missing_dependencies)
    if(NOT ALPHA_INSTALL_SYSTEM_DEPENDENCIES OR ALPHA_TOOLCHAIN_OFFLINE)
        message(FATAL_ERROR
            "Missing system dependencies: ${ARGN}\n"
            "Automatic installation is disabled."
        )
    endif()

    message(STATUS
        "Missing dependencies: ${ARGN}"
    )
endfunction()

# ============================================================
# Debian / Ubuntu
# ============================================================

function(alpha_apt_dependencies)
    alpha_find_host_program(
        APT_GET_EXECUTABLE
        apt-get
    )

    alpha_find_host_program(
        DPKG_QUERY_EXECUTABLE
        dpkg-query
    )

    if(NOT APT_GET_EXECUTABLE
        OR NOT DPKG_QUERY_EXECUTABLE)

        message(FATAL_ERROR
            "APT package manager is unavailable"
        )
    endif()

    set(PACKAGES ${ARGN})
    if(NOT PACKAGES)
        set(PACKAGES build-essential flex bison texinfo gawk patch file xz-utils
            libgmp-dev libmpfr-dev libmpc-dev libisl-dev zlib1g-dev libzstd-dev)
    endif()

    set(MISSING_PACKAGES "")

    foreach(PACKAGE IN LISTS PACKAGES)
        execute_process(
            COMMAND
                "${DPKG_QUERY_EXECUTABLE}"
                -W
                "-f=\${Status}"
                "${PACKAGE}"
            RESULT_VARIABLE PACKAGE_RESULT
            OUTPUT_VARIABLE PACKAGE_STATUS
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )

        if(NOT PACKAGE_RESULT STREQUAL "0"
            OR NOT PACKAGE_STATUS
                STREQUAL "install ok installed")

            list(APPEND
                MISSING_PACKAGES
                "${PACKAGE}"
            )
        endif()
    endforeach()

    if(NOT MISSING_PACKAGES)
        message(STATUS
            "All APT dependencies are installed"
        )
        return()
    endif()

    alpha_check_missing_dependencies(
        ${MISSING_PACKAGES}
    )

    alpha_get_privilege_command(
        PRIVILEGE_COMMAND
    )

    get_property(updated GLOBAL PROPERTY ALPHA_APT_UPDATED)
    if(NOT updated)
        alpha_execute(NAME "Updating APT repositories"
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            COMMAND ${PRIVILEGE_COMMAND} "${APT_GET_EXECUTABLE}" update)
        set_property(GLOBAL PROPERTY ALPHA_APT_UPDATED TRUE)
    endif()

    alpha_execute(
        NAME "Installing APT dependencies"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMAND
            ${PRIVILEGE_COMMAND}
            "${APT_GET_EXECUTABLE}"
            install -y --no-remove --no-install-recommends ${MISSING_PACKAGES}
    )
endfunction()

# ============================================================
# Arch Linux / CachyOS / Manjaro
# ============================================================

function(alpha_pacman_dependencies)
    alpha_find_host_program(
        PACMAN_EXECUTABLE
        pacman
    )

    set(PACKAGES
        base-devel
        gcc
        binutils
        make
        flex
        bison
        texinfo
        curl
        wget
        xz
        gmp
        mpfr
        libmpc
        isl
        zlib
        zstd
    )

    set(MISSING_PACKAGES "")

    foreach(PACKAGE IN LISTS PACKAGES)
        execute_process(
            COMMAND
                "${PACMAN_EXECUTABLE}"
                -Q "${PACKAGE}"
            RESULT_VARIABLE PACKAGE_RESULT
            OUTPUT_QUIET
            ERROR_QUIET
        )

        if(NOT PACKAGE_RESULT STREQUAL "0")
            list(APPEND
                MISSING_PACKAGES
                "${PACKAGE}"
            )
        endif()
    endforeach()

    if(NOT MISSING_PACKAGES)
        message(STATUS
            "All Pacman dependencies are installed"
        )
        return()
    endif()

    alpha_check_missing_dependencies(
        ${MISSING_PACKAGES}
    )

    alpha_get_privilege_command(
        PRIVILEGE_COMMAND
    )

    alpha_execute(
        NAME "Installing Pacman dependencies"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMAND
            ${PRIVILEGE_COMMAND}
            "${PACMAN_EXECUTABLE}"
            -S
            --needed
            --noconfirm
            ${MISSING_PACKAGES}
    )
endfunction()

# ============================================================
# RPM package validation
# ============================================================

function(alpha_get_missing_rpm_packages OUTPUT_VARIABLE)
    alpha_find_host_program(
        RPM_EXECUTABLE
        rpm
    )

    if(NOT RPM_EXECUTABLE)
        message(FATAL_ERROR
            "RPM package manager is unavailable"
        )
    endif()

    set(MISSING_PACKAGES "")

    foreach(PACKAGE IN LISTS ARGN)
        execute_process(
            COMMAND
                "${RPM_EXECUTABLE}"
                -q "${PACKAGE}"
            RESULT_VARIABLE PACKAGE_RESULT
            OUTPUT_QUIET
            ERROR_QUIET
        )

        if(NOT PACKAGE_RESULT STREQUAL "0")
            list(APPEND
                MISSING_PACKAGES
                "${PACKAGE}"
            )
        endif()
    endforeach()

    set(
        ${OUTPUT_VARIABLE}
        "${MISSING_PACKAGES}"
        PARENT_SCOPE
    )
endfunction()

# ============================================================
# Fedora / RHEL
# ============================================================

function(alpha_dnf_dependencies)
    alpha_find_host_program(
        DNF_EXECUTABLE
        dnf dnf5
    )

    set(PACKAGES
        gcc
        gcc-c++
        binutils
        make
        flex
        bison
        texinfo
        curl
        wget
        xz
        gmp-devel
        mpfr-devel
        libmpc-devel
        isl-devel
        zlib-devel
        libzstd-devel
    )

    alpha_get_missing_rpm_packages(
        MISSING_PACKAGES
        ${PACKAGES}
    )

    if(NOT MISSING_PACKAGES)
        message(STATUS
            "All DNF dependencies are installed"
        )
        return()
    endif()

    alpha_check_missing_dependencies(
        ${MISSING_PACKAGES}
    )

    alpha_get_privilege_command(
        PRIVILEGE_COMMAND
    )

    alpha_execute(
        NAME "Installing DNF dependencies"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMAND
            ${PRIVILEGE_COMMAND}
            "${DNF_EXECUTABLE}"
            install -y ${MISSING_PACKAGES}
    )
endfunction()

# ============================================================
# openSUSE
# ============================================================

function(alpha_zypper_dependencies)
    alpha_find_host_program(
        ZYPPER_EXECUTABLE
        zypper
    )

    set(PACKAGES
        gcc
        gcc-c++
        binutils
        make
        flex
        bison
        texinfo
        curl
        wget
        xz
        gmp-devel
        mpfr-devel
        mpc-devel
        isl-devel
        zlib-devel
        libzstd-devel
    )

    alpha_get_missing_rpm_packages(
        MISSING_PACKAGES
        ${PACKAGES}
    )

    if(NOT MISSING_PACKAGES)
        message(STATUS
            "All Zypper dependencies are installed"
        )
        return()
    endif()

    alpha_check_missing_dependencies(
        ${MISSING_PACKAGES}
    )

    alpha_get_privilege_command(
        PRIVILEGE_COMMAND
    )

    alpha_execute(
        NAME "Installing Zypper dependencies"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMAND
            ${PRIVILEGE_COMMAND}
            "${ZYPPER_EXECUTABLE}"
            --non-interactive
            install
            ${MISSING_PACKAGES}
    )
endfunction()

# ============================================================
# Linux package manager detection
# ============================================================

function(alpha_linux_dependencies)
    alpha_find_host_program(ALPHA_APT apt-get)
    alpha_find_host_program(ALPHA_PACMAN pacman)
    alpha_find_host_program(ALPHA_DNF dnf dnf5)
    alpha_find_host_program(ALPHA_ZYPPER zypper)

    if(ALPHA_PACMAN)
        message(STATUS
            "Detected package manager: Pacman"
        )
        alpha_pacman_dependencies()

    elseif(ALPHA_APT)
        message(STATUS
            "Detected package manager: APT"
        )
        alpha_apt_dependencies()

    elseif(ALPHA_ZYPPER)
        message(STATUS
            "Detected package manager: Zypper"
        )
        alpha_zypper_dependencies()

    elseif(ALPHA_DNF)
        message(STATUS
            "Detected package manager: DNF"
        )
        alpha_dnf_dependencies()

    else()
        message(FATAL_ERROR
            "Unsupported Linux package manager.\n"
            "Supported: APT, Pacman, DNF, Zypper."
        )
    endif()
endfunction()

# ============================================================
# Linux GCC configuration
# ============================================================

function(alpha_linux_configure)
    if(EXISTS "${ALPHA_GCC_BUILD_DIR}/Makefile")
        message(STATUS
            "Reusing existing GCC configuration"
        )
        return()
    endif()

    alpha_get_bootstrap_option(
        BOOTSTRAP_OPTION
    )

    alpha_execute(
        NAME "Configuring Linux GCC"
        WORKING_DIRECTORY "${ALPHA_GCC_BUILD_DIR}"
        COMMAND
            "${CMAKE_COMMAND}" -E env "CFLAGS=-O2 -g0" "CXXFLAGS=-O2 -g0"
            "${ALPHA_GCC_SOURCE_DIR}/configure"
            "--prefix=${ALPHA_GCC_INSTALL_DIR}"
            --disable-nls
            --disable-multilib
            --enable-languages=c,c++
            --disable-werror
            --with-system-zlib
            "${BOOTSTRAP_OPTION}"
    )
endfunction()

# ============================================================
# Linux GCC build
# ============================================================

function(alpha_linux_build)
    alpha_get_build_jobs(JOBS)

    alpha_find_host_program(
        MAKE_EXECUTABLE
        gmake make
    )

    if(NOT MAKE_EXECUTABLE)
        message(FATAL_ERROR
            "GNU Make is unavailable"
        )
    endif()

    alpha_execute(
        NAME "Building Linux GCC with ${JOBS} jobs"
        WORKING_DIRECTORY "${ALPHA_GCC_BUILD_DIR}"
        COMMAND
            "${MAKE_EXECUTABLE}"
            "-j${JOBS}"
    )
endfunction()

# ============================================================
# Linux GCC installation
# ============================================================

function(alpha_linux_install)
    alpha_find_host_program(
        MAKE_EXECUTABLE
        gmake make
    )

    alpha_execute(
        NAME "Installing Linux GCC"
        WORKING_DIRECTORY "${ALPHA_GCC_BUILD_DIR}"
        COMMAND
            "${MAKE_EXECUTABLE}"
            install
    )
endfunction()

# ============================================================
# Linux toolchain
# ============================================================

function(alpha_linux_toolchain)
    alpha_linux_dependencies()
    alpha_linux_configure()
    alpha_linux_build()
    alpha_linux_install()
endfunction()

# ============================================================
# Windows MSYS2 command execution
# ============================================================

function(alpha_windows_execute NAME SCRIPT)
    message(STATUS "${NAME}...")
    # Keep GCC's version probes inside its exported source tree.
    string(PREPEND SCRIPT [=[
        export GIT_CEILING_DIRECTORIES="$(dirname "$(cygpath -u "$ALPHA_GCC_SOURCE_DIR")")"
    ]=])

    execute_process(
        COMMAND
            "${CMAKE_COMMAND}" -E env
            "MSYSTEM=UCRT64"
            "CHERE_INVOKING=1"
            "MSYS2_PATH_TYPE=minimal"
            "ALPHA_GCC_SOURCE_DIR=${ALPHA_GCC_SOURCE_DIR}"
            "ALPHA_GCC_BUILD_DIR=${ALPHA_GCC_BUILD_DIR}"
            "ALPHA_GCC_INSTALL_DIR=${ALPHA_GCC_INSTALL_DIR}"
            "${ALPHA_MSYS2_BASH}"
            --login
            -c "${SCRIPT}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        RESULT_VARIABLE RESULT
    )

    if(NOT RESULT STREQUAL "0")
        message(FATAL_ERROR
            "${NAME} failed: ${RESULT}"
        )
    endif()

    message(STATUS "${NAME}: success")
endfunction()

# ============================================================
# GCC's in-tree compiler needs the target CRT and headers while building
# libgcc. Export only these packages, excluding the bootstrap GCC's own STL.
# ============================================================

function(alpha_windows_prepare_target)
    alpha_windows_execute("Preparing MinGW-w64 UCRT headers and libraries" [=[
        set -eo pipefail
        export PATH=/ucrt64/bin:/usr/bin:$PATH
        INSTALL_DIR=$(cygpath -u "$ALPHA_GCC_INSTALL_DIR")
        TARGET_DIR="$INSTALL_DIR/x86_64-w64-mingw32"
        mkdir -p "$TARGET_DIR/bin" "$INSTALL_DIR/bin"
        pacman -Qlq mingw-w64-ucrt-x86_64-{headers,crt,winpthreads,windows-default-manifest} |
            sed -nE 's@^/ucrt64/((include|lib)/.*[^/])$@\1@p' |
            tar -C /ucrt64 -cf - -T - |
            tar -C "$TARGET_DIR" -xf -
        test -f "$TARGET_DIR/include/windows.h"
        test -f "$TARGET_DIR/lib/crt2.o"
        for TOOL in as ld ar nm ranlib strip objcopy objdump readelf dlltool windres size strings c++filt addr2line; do
            cp "/ucrt64/bin/$TOOL.exe" "$INSTALL_DIR/bin/"
            cp "/ucrt64/bin/$TOOL.exe" "$TARGET_DIR/bin/"
        done
    ]=])
endfunction()

# ============================================================
# Windows GCC configuration
# ============================================================

function(alpha_windows_configure)
    if(EXISTS "${ALPHA_GCC_BUILD_DIR}/Makefile")
        message(STATUS
            "Reusing existing Windows GCC configuration"
        )
        return()
    endif()

    alpha_get_bootstrap_option(
        BOOTSTRAP_OPTION
    )

    set(SCRIPT [=[
        set -e

        SOURCE_DIR=$(cygpath -u "$ALPHA_GCC_SOURCE_DIR")
        BUILD_DIR=$(cygpath -u "$ALPHA_GCC_BUILD_DIR")
        INSTALL_DIR=$(cygpath -u "$ALPHA_GCC_INSTALL_DIR")

        export PATH="/ucrt64/bin:/usr/bin:$PATH"

        export CC=/ucrt64/bin/gcc
        export CXX=/ucrt64/bin/g++
        export AR=/ucrt64/bin/ar
        export AS=/ucrt64/bin/as
        export LD=/ucrt64/bin/ld
        export NM=/ucrt64/bin/nm
        export RANLIB=/ucrt64/bin/ranlib

        cd "$BUILD_DIR"

        # Keep gtyp-input.list readable by native Windows build tools.
        bash "$(realpath --relative-to=. "$SOURCE_DIR")/configure" \
            --prefix="$INSTALL_DIR" \
            --build=x86_64-w64-mingw32 \
            --host=x86_64-w64-mingw32 \
            --target=x86_64-w64-mingw32 \
            --with-default-msvcrt=ucrt \
            --disable-fixincludes \
            --disable-werror \
            --enable-languages=c,c++,lto \
            --enable-lto \
            --enable-linker-plugin \
            --enable-threads=win32 \
            --enable-shared \
            --enable-static \
            --disable-nls \
            --disable-multilib \
            --disable-win32-registry \
            --with-system-zlib \
            --with-gmp=/ucrt64 \
            --with-mpfr=/ucrt64 \
            --with-mpc=/ucrt64 \
            --with-isl=/ucrt64 \
            --with-zstd=/ucrt64 \
            @BOOTSTRAP_OPTION@
    ]=])

    string(CONFIGURE
        "${SCRIPT}"
        SCRIPT
        @ONLY
    )

    alpha_windows_execute(
        "Configuring Windows GCC"
        "${SCRIPT}"
    )
endfunction()

# ============================================================
# Windows GCC build
# ============================================================

function(alpha_windows_build)
    alpha_get_build_jobs(JOBS)

    set(SCRIPT [=[
        set -e

        export PATH="/ucrt64/bin:/usr/bin:$PATH"

        BUILD_DIR=$(cygpath -u "$ALPHA_GCC_BUILD_DIR")

        cd "$BUILD_DIR"

        make -j@JOBS@
    ]=])

    string(CONFIGURE
        "${SCRIPT}"
        SCRIPT
        @ONLY
    )

    alpha_windows_execute(
        "Building Windows GCC with ${JOBS} jobs"
        "${SCRIPT}"
    )
endfunction()

# ============================================================
# Windows GCC installation
# ============================================================

function(alpha_windows_install)
    set(SCRIPT [=[
        set -e

        export PATH="/ucrt64/bin:/usr/bin:$PATH"

        BUILD_DIR=$(cygpath -u "$ALPHA_GCC_BUILD_DIR")
        INSTALL_DIR=$(cygpath -u "$ALPHA_GCC_INSTALL_DIR")

        cd "$BUILD_DIR"

        make install
    ]=])

    alpha_windows_execute(
        "Installing Windows GCC"
        "${SCRIPT}"
    )
endfunction()

# ============================================================
# Windows toolchain
# ============================================================

function(alpha_windows_toolchain)
    if(NOT ALPHA_HOST_ARCH STREQUAL "x86_64")
        message(FATAL_ERROR
            "Windows GCC currently supports x86-64 only"
        )
    endif()

    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/WindowsMSYS.cmake")
    alpha_windows_msys(msys UCRT64)
    set(ALPHA_MSYS2_BASH "${msys}/usr/bin/bash.exe")
    set(recipes "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/toolchains/GCC/Recipes/Canadian")
    include("${recipes}/Compiler.cmake")
    file(STRINGS "${ALPHA_GCC_BUILD_DIR}/.alpha-build-config" fingerprint LIMIT_COUNT 1)
    string(SUBSTRING "${fingerprint}" 0 12 revision)
    alpha_canadian_patch_gcc(ALPHA_GCC_SOURCE_DIR "${ALPHA_GCC_SOURCE_DIR}"
        "${ALPHA_GCC_CACHE_DIR}/${revision}" "${recipes}/gcc-16.2-real192.patch")
    alpha_windows_prepare_target()
    alpha_windows_configure()
    alpha_windows_build()
    alpha_windows_install()
    file(STRINGS "${ALPHA_GCC_SOURCE_DIR}/gcc/BASE-VER" version LIMIT_COUNT 1)
    alpha_windows_stage_gnu_runtime("${msys}/ucrt64" "${ALPHA_GCC_INSTALL_DIR}"
        x86_64-w64-mingw32 "${version}")
endfunction()

# ============================================================
# Toolchain smoke test
# ============================================================

function(alpha_validate_toolchain)
    alpha_get_compiler_paths(
        GCC_EXECUTABLE
        GXX_EXECUTABLE
    )

    if(NOT EXISTS "${GCC_EXECUTABLE}"
        OR NOT EXISTS "${GXX_EXECUTABLE}")

        message(FATAL_ERROR
            "GCC installation is incomplete"
        )
    endif()

    set(TEST_DIRECTORY
        "${ALPHA_GCC_CACHE_DIR}/validation"
    )

    file(MAKE_DIRECTORY
        "${TEST_DIRECTORY}"
    )

    set(TEST_SOURCE
        "${TEST_DIRECTORY}/main.cpp"
    )

    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(TEST_EXECUTABLE
            "${TEST_DIRECTORY}/test.exe"
        )
    else()
        set(TEST_EXECUTABLE
            "${TEST_DIRECTORY}/test"
        )
    endif()

    file(WRITE "${TEST_SOURCE}" [=[
#include <iostream>
#include <vector>
#include <numeric>

int main()
{
    std::vector<int> values{1, 2, 3};

    const auto result = std::accumulate(
        values.begin(),
        values.end(),
        0
    );

    std::cout << result << '\n';

    return result == 6 ? 0 : 1;
}
]=])

    alpha_execute(
        NAME "Validating GCC compilation and linking"
        WORKING_DIRECTORY "${TEST_DIRECTORY}"
        COMMAND
            "${GXX_EXECUTABLE}"
            -std=c++20
            -static-libgcc
            -static-libstdc++
            "${TEST_SOURCE}"
            -o "${TEST_EXECUTABLE}"
    )

    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        alpha_execute(
            NAME "Validating GCC generated executable"
            WORKING_DIRECTORY "${TEST_DIRECTORY}"
            COMMAND
                "${CMAKE_COMMAND}" -E env
                "PATH=${ALPHA_GCC_INSTALL_DIR}/bin"
                "${TEST_EXECUTABLE}"
        )
    else()
        alpha_execute(
            NAME "Validating GCC generated executable"
            WORKING_DIRECTORY "${TEST_DIRECTORY}"
            COMMAND
                "${TEST_EXECUTABLE}"
        )
    endif()

    message(STATUS
        "GCC toolchain validation completed"
    )
endfunction()

# ============================================================
# Save toolchain fingerprint
# ============================================================

function(alpha_write_install_stamp)
    alpha_get_toolchain_fingerprint(
        FINGERPRINT
    )

    file(WRITE
        "${ALPHA_GCC_INSTALL_STAMP}"
        "${FINGERPRINT}\n"
    )
endfunction()

# ============================================================
# Project deployment
# ============================================================

function(alpha_deploy_toolchain)
    install(
        DIRECTORY
            "${ALPHA_GCC_INSTALL_DIR}/"
        DESTINATION
            "${ALPHA_GCC_DEPLOY_DIR}"
        USE_SOURCE_PERMISSIONS
        PATTERN ".alpha-installed" EXCLUDE
    )

    message(STATUS
        "GCC deployment directory: "
        "${CMAKE_INSTALL_PREFIX}/${ALPHA_GCC_DEPLOY_DIR}"
    )
endfunction()

# ============================================================
# Main toolchain setup
# ============================================================

function(alpha_prepare_native_gcc root)
    message(STATUS
        "Preparing AlphaEngine GCC toolchain"
    )

    message(STATUS
        "Host: ${ALPHA_HOST_PLATFORM}-${ALPHA_HOST_ARCH}"
    )

    if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"
        AND NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")

        message(FATAL_ERROR
            "Unsupported host system: "
            "${CMAKE_HOST_SYSTEM_NAME}"
        )
    endif()

    alpha_prerequisites()

    file(MAKE_DIRECTORY
        "${ALPHA_GCC_CACHE_DIR}"
    )

    # Prevent simultaneous GCC builds from different presets.

    file(LOCK
        "${ALPHA_GCC_CACHE_DIR}/.alpha-build.lock"
        GUARD FUNCTION
        TIMEOUT 7200
        RESULT_VARIABLE LOCK_RESULT
    )

    if(NOT LOCK_RESULT STREQUAL "0")
        message(FATAL_ERROR
            "Cannot acquire GCC build lock: ${LOCK_RESULT}"
        )
    endif()

    alpha_check_cached_toolchain(
        TOOLCHAIN_AVAILABLE
    )

    if(NOT TOOLCHAIN_AVAILABLE)
        if(NOT ALPHA_TOOLCHAIN_ALLOW_SOURCE OR NOT ALPHA_TOOLCHAIN_AUTO_ACQUIRE)
            message(FATAL_ERROR "No managed native GCC package or installation. Source builds are disabled.")
        endif()
        alpha_prepare_build_directory()

        file(REMOVE
            "${ALPHA_GCC_INSTALL_STAMP}"
        )

        if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
            alpha_linux_toolchain()

        elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
            alpha_windows_toolchain()
        endif()

        alpha_validate_toolchain()
        alpha_write_install_stamp()

        message(STATUS
            "GCC toolchain installed successfully"
        )
    endif()

endfunction()

function(alpha_validate_native_gcc root out)
    # Force rebuild applies to preparation, not post-install validation.
    set(ALPHA_GCC_FORCE_REBUILD OFF)
    alpha_check_cached_toolchain(valid)
    set(${out} "${valid}" PARENT_SCOPE)
endfunction()

function(alpha_setup_toolchain)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/toolchains/Acquire.cmake")

    set(prebuilt_target "")

    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        set(prebuilt_target linux-x86_64)
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(prebuilt_target windows-x86_64)
    endif()

    # Keep existing builds on the source compiler selected by their cache,
    # even when a new prebuilt release becomes available later.
    alpha_get_compiler_paths(local_cc local_cxx)
    if(CMAKE_CXX_COMPILER STREQUAL local_cxx OR ALPHA_HOST_CXX_COMPILER STREQUAL local_cxx)
        set(prebuilt_target "")
    endif()
    if(prebuilt_target AND NOT ALPHA_GCC_FORCE_REBUILD)
        alpha_acquire_prebuilt_toolchain(
            prebuilt_root
            "${prebuilt_target}"
        )

        if(prebuilt_root)
            alpha_get_prebuilt_drivers(
                "${prebuilt_root}"
                prebuilt_gcc
                prebuilt_gxx
            )

            set(ALPHA_GCC_EXECUTABLE
                "${prebuilt_gcc}"
                PARENT_SCOPE
            )

            set(ALPHA_GXX_EXECUTABLE
                "${prebuilt_gxx}"
                PARENT_SCOPE
            )

            set(ALPHA_PREBUILT_TOOLCHAIN_ROOT
                "${prebuilt_root}"
                PARENT_SCOPE
            )

            set(ALPHA_GCC_INSTALL_DIR
                "${prebuilt_root}"
                PARENT_SCOPE
            )

            message(STATUS
                "AlphaEngine prebuilt native toolchain is ready")

            message(STATUS "GCC: ${prebuilt_gcc}")
            message(STATUS "G++: ${prebuilt_gxx}")

            return()
        endif()
    endif()

    if(NOT DEFINED ALPHA_GCC_BOOTSTRAP)
        alpha_default_bootstrap(default_bootstrap)
        set(ALPHA_GCC_BOOTSTRAP "${default_bootstrap}" CACHE BOOL "Enable three-stage GCC bootstrap build")
    endif()
    message(STATUS "Checking native GCC source build")

    alpha_acquire_existing_toolchain(root ROOT "${ALPHA_GCC_CACHE_DIR}"
        PREPARE alpha_prepare_native_gcc VALIDATE alpha_validate_native_gcc)

    if(CMAKE_HOST_WIN32)
        set(ALPHA_MANAGED_LTO_COMPATIBILITY "real192-v1" PARENT_SCOPE)
    endif()

    alpha_get_compiler_paths(
        GCC_EXECUTABLE
        GXX_EXECUTABLE
    )

    set(
        ALPHA_GCC_EXECUTABLE
        "${GCC_EXECUTABLE}"
        PARENT_SCOPE
    )

    set(
        ALPHA_GXX_EXECUTABLE
        "${GXX_EXECUTABLE}"
        PARENT_SCOPE
    )

    message(STATUS
        "AlphaEngine toolchain is ready"
    )
endfunction()
