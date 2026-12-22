include_guard(GLOBAL)

set(ALPHA_TARGET "" CACHE STRING "Desktop target: linux or windows")
# A group can resolve a newer compiler than an existing child build uses.
# Changing compilers in-place makes CMake discard the child's preset cache.
# Treat the group selection as the default for a new build only.
if(DEFINED ALPHA_GROUP_CROSS_ROOT)
    if(ALPHA_CROSS_ROOT AND NOT ALPHA_CROSS_ROOT STREQUAL ALPHA_GROUP_CROSS_ROOT)
        message(STATUS "Keeping cached ${ALPHA_TARGET} toolchain: ${ALPHA_CROSS_ROOT}. Use --fresh on the child preset to change it.")
    elseif(NOT ALPHA_CROSS_ROOT)
        set(ALPHA_CROSS_ROOT "${ALPHA_GROUP_CROSS_ROOT}" CACHE PATH "Host-runnable GNU toolchain" FORCE)
    endif()
    unset(ALPHA_GROUP_CROSS_ROOT CACHE)
endif()
set(ALPHA_CROSS_ROOT "" CACHE PATH "Host-runnable GNU toolchain")
set(ALPHA_CROSS_SYSROOT "" CACHE PATH "Optional target sysroot")
set(ALPHA_CROSS_TRIPLE "" CACHE STRING "Optional GNU target triple")
set(ALPHA_CROSS_VERSION "16.2.0" CACHE STRING "Required GCC version")

option(ALPHA_CROSS_LTO "Enable GCC LTO-aware archive tools" OFF)

if(NOT ALPHA_TARGET MATCHES "^(linux|windows)$")
    message(FATAL_ERROR "ALPHA_TARGET must be linux or windows")
endif()

if(NOT ALPHA_CROSS_ROOT)
    if(ALPHA_TARGET STREQUAL "windows")
        include("${CMAKE_CURRENT_LIST_DIR}/toolchains/ResolveWindows.cmake")
        alpha_resolve_windows_toolchain(acquired_root)
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "Use the native Linux preset for Linux-to-Linux builds.")
    else()
        include("${CMAKE_CURRENT_LIST_DIR}/toolchains/ResolveLinux.cmake")
        alpha_resolve_linux_toolchain(acquired_root)
    endif()
    if(acquired_root)
        set(ALPHA_CROSS_ROOT "${acquired_root}"
            CACHE PATH "Host-runnable GNU toolchain" FORCE)
        message(STATUS "Automatically acquired desktop toolchain: ${ALPHA_CROSS_ROOT}")
    endif()
endif()

if(NOT ALPHA_CROSS_ROOT)
    message(FATAL_ERROR "No GNU toolchain for ${ALPHA_TARGET}. Supply ALPHA_CROSS_ROOT, a V2 archive, or enable automatic source builds.")
elseif(NOT IS_ABSOLUTE "${ALPHA_CROSS_ROOT}" OR
   NOT IS_DIRECTORY "${ALPHA_CROSS_ROOT}/bin")
    message(FATAL_ERROR
        "Invalid GNU toolchain root: ${ALPHA_CROSS_ROOT}")
endif()

if(CMAKE_HOST_WIN32)
    set(suffix ".exe")
else()
    set(suffix "")
endif()

if(NOT ALPHA_CROSS_ARCH)
    if(ALPHA_CROSS_TRIPLE)
        string(REGEX REPLACE "-.*$" "" ALPHA_CROSS_ARCH "${ALPHA_CROSS_TRIPLE}")
    elseif(ALPHA_TARGET_ARCH)
        set(ALPHA_CROSS_ARCH "${ALPHA_TARGET_ARCH}")
    else()
        set(ALPHA_CROSS_ARCH x86_64)
    endif()
endif()
set(CMAKE_SYSTEM_PROCESSOR "${ALPHA_CROSS_ARCH}")

if(ALPHA_TARGET STREQUAL "linux")
    set(CMAKE_SYSTEM_NAME Linux)
    set(candidates "${ALPHA_CROSS_ARCH}-pc-linux-gnu" "${ALPHA_CROSS_ARCH}-linux-gnu")
else()
    set(CMAKE_SYSTEM_NAME Windows)
    set(candidates "${ALPHA_CROSS_ARCH}-w64-mingw32")
endif()

if(ALPHA_CROSS_TRIPLE)
    set(candidates "${ALPHA_CROSS_TRIPLE}")
endif()

set(triple "")

foreach(candidate IN LISTS candidates)
    if(EXISTS
        "${ALPHA_CROSS_ROOT}/bin/${candidate}-g++${suffix}")
        set(triple "${candidate}")
        break()
    endif()
endforeach()

if(NOT triple)
    message(FATAL_ERROR
        "No matching GNU compiler in ${ALPHA_CROSS_ROOT}/bin")
endif()

set(ALPHA_CROSS_TRIPLE "${triple}")

function(alpha_cross_set_tool variable executable)
    set(path
        "${ALPHA_CROSS_ROOT}/bin/${triple}-${executable}${suffix}")

    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
        message(FATAL_ERROR
            "Missing GNU tool: ${executable}\n"
            "Expected: ${path}")
    endif()

    set(${variable} "${path}"
        CACHE FILEPATH "AlphaEngine GNU tool: ${executable}" FORCE)

    set(${variable} "${path}" PARENT_SCOPE)
endfunction()

alpha_cross_set_tool(CMAKE_C_COMPILER gcc)
alpha_cross_set_tool(CMAKE_CXX_COMPILER g++)

foreach(compiler IN ITEMS
    "${CMAKE_C_COMPILER}"
    "${CMAKE_CXX_COMPILER}"
)
    execute_process(
        COMMAND "${compiler}" -dumpmachine
        OUTPUT_VARIABLE actual_triple
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    execute_process(
        COMMAND "${compiler}" -dumpfullversion
        OUTPUT_VARIABLE actual_version
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(NOT actual_triple STREQUAL triple)
        message(FATAL_ERROR
            "Unexpected compiler target: ${actual_triple}")
    endif()

    if(NOT actual_version VERSION_EQUAL ALPHA_CROSS_VERSION)
        message(FATAL_ERROR
            "Expected GCC ${ALPHA_CROSS_VERSION}, got ${actual_version}")
    endif()
endforeach()

alpha_cross_set_tool(CMAKE_AR ar)
alpha_cross_set_tool(CMAKE_RANLIB ranlib)
alpha_cross_set_tool(CMAKE_LINKER ld)
alpha_cross_set_tool(CMAKE_NM nm)
alpha_cross_set_tool(CMAKE_STRIP strip)
alpha_cross_set_tool(CMAKE_OBJCOPY objcopy)
alpha_cross_set_tool(CMAKE_OBJDUMP objdump)

if(ALPHA_CROSS_LTO)
    alpha_cross_set_tool(CMAKE_C_COMPILER_AR gcc-ar)
    alpha_cross_set_tool(CMAKE_CXX_COMPILER_AR gcc-ar)
    alpha_cross_set_tool(CMAKE_C_COMPILER_RANLIB gcc-ranlib)
    alpha_cross_set_tool(CMAKE_CXX_COMPILER_RANLIB gcc-ranlib)
else()
    set(CMAKE_C_COMPILER_AR "${CMAKE_AR}")
    set(CMAKE_CXX_COMPILER_AR "${CMAKE_AR}")

    set(CMAKE_C_COMPILER_RANLIB "${CMAKE_RANLIB}")
    set(CMAKE_CXX_COMPILER_RANLIB "${CMAKE_RANLIB}")

    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
endif()

if(ALPHA_TARGET STREQUAL "linux")
    if(NOT ALPHA_CROSS_SYSROOT AND IS_DIRECTORY "${ALPHA_CROSS_ROOT}/${triple}/sysroot/usr/include")
        set(ALPHA_CROSS_SYSROOT "${ALPHA_CROSS_ROOT}/${triple}/sysroot")
    elseif(NOT ALPHA_CROSS_SYSROOT)
        execute_process(
            COMMAND "${CMAKE_CXX_COMPILER}" -print-sysroot
            OUTPUT_VARIABLE ALPHA_CROSS_SYSROOT
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
        )
    endif()

    if(NOT IS_DIRECTORY "${ALPHA_CROSS_SYSROOT}/usr/include")
        message(FATAL_ERROR
            "Incomplete Linux sysroot: ${ALPHA_CROSS_SYSROOT}")
    endif()

    set(CMAKE_SYSROOT "${ALPHA_CROSS_SYSROOT}")
    # GNU ld needs the target directories for transitive dependencies of
    # shared libraries, including X11 and GL. Do not embed build paths in ELF.
    foreach(libdir IN ITEMS usr/lib/${ALPHA_CROSS_ARCH}-linux-gnu lib/${ALPHA_CROSS_ARCH}-linux-gnu)
        if(IS_DIRECTORY "${CMAKE_SYSROOT}/${libdir}")
            string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " \"-Wl,-rpath-link,${CMAKE_SYSROOT}/${libdir}\"")
            string(APPEND CMAKE_SHARED_LINKER_FLAGS_INIT " \"-Wl,-rpath-link,${CMAKE_SYSROOT}/${libdir}\"")
            string(APPEND CMAKE_MODULE_LINKER_FLAGS_INIT " \"-Wl,-rpath-link,${CMAKE_SYSROOT}/${libdir}\"")
        endif()
    endforeach()

    set(CMAKE_FIND_ROOT_PATH
        "${ALPHA_CROSS_SYSROOT}"
        "${ALPHA_CROSS_ROOT}/${triple}"
    )
else()
    alpha_cross_set_tool(CMAKE_RC_COMPILER windres)
    alpha_cross_set_tool(CMAKE_DLLTOOL dlltool)

    set(CMAKE_FIND_ROOT_PATH
        "${ALPHA_CROSS_ROOT}/${triple}"
    )
endif()

list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
    ALPHA_TARGET
    ALPHA_CROSS_ROOT
    ALPHA_CROSS_SYSROOT
    ALPHA_CROSS_TRIPLE
    ALPHA_CROSS_ARCH
    ALPHA_CROSS_VERSION
    ALPHA_CROSS_LTO
    ALPHA_USE_PREBUILT_TOOLCHAINS
    ALPHA_TOOLCHAIN_V2_CACHE
    ALPHA_TOOLCHAIN_V2_PACKAGES
    ALPHA_TOOLCHAIN_V2_LOCK
    ALPHA_TOOLCHAIN_V2_URL
    ALPHA_TOOLCHAIN_V2_OFFLINE
)

list(REMOVE_DUPLICATES CMAKE_TRY_COMPILE_PLATFORM_VARIABLES)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

message(STATUS "AlphaEngine GNU toolchain")
message(STATUS "  Host: ${CMAKE_HOST_SYSTEM_NAME}")
message(STATUS "  Target: ${triple}")
message(STATUS "  GCC: ${ALPHA_CROSS_VERSION}")
message(STATUS "  Root: ${ALPHA_CROSS_ROOT}")
message(STATUS "  Sysroot: ${ALPHA_CROSS_SYSROOT}")
message(STATUS "  LTO tools: ${ALPHA_CROSS_LTO}")
