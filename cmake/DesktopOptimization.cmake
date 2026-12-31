include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Optimization.cmake")

option(ALPHA_LTO_DYNAMIC_MODULES
    "Enable LTO for dynamically loaded AlphaEngine modules" OFF)

set(ALPHA_CPU "DEFAULT" CACHE STRING "Minimum CPU for desktop code, independent of the optimization level")
set_property(CACHE ALPHA_CPU PROPERTY STRINGS DEFAULT X86_64 X86_64_V2 X86_64_V3 X86_64_V4 NATIVE)

function(alpha_desktop_cpu out)
    string(TOUPPER "${ALPHA_CPU}" cpu)
    set(${out} "" PARENT_SCOPE)
    if(cpu STREQUAL "DEFAULT")
        return()
    endif()
    set(levels X86_64 X86_64_V2 X86_64_V3 X86_64_V4)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
    if(NOT arch MATCHES "^(x86_64|x64|amd64)$" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
       NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$" OR MSVC)
        message(FATAL_ERROR "ALPHA_CPU=${cpu} requires an x86-64 GCC or Clang target")
    endif()
    if(cpu STREQUAL "NATIVE")
        if(CMAKE_CROSSCOMPILING)
            message(FATAL_ERROR "Use an explicit ALPHA_CPU when cross-compiling. NATIVE targets the build machine.")
        endif()
        set(options -march=native)
    elseif(cpu IN_LIST levels)
        list(FIND levels "${cpu}" level)
        list(FIND levels "${AlphaEngine_CPU}" required)
        if(required GREATER level OR AlphaEngine_CPU STREQUAL "NATIVE")
            message(FATAL_ERROR "Rebuild the ${AlphaEngine_CPU} SDK for ALPHA_CPU=${cpu} first")
        endif()
        string(TOLOWER "${cpu}" architecture)
        string(REPLACE "_" "-" architecture "${architecture}")
        set(options "-march=${architecture}" -mtune=generic)
    else()
        message(FATAL_ERROR "Invalid ALPHA_CPU: ${ALPHA_CPU}")
    endif()
    if(DEFINED ALPHA_SIMD AND NOT ALPHA_SIMD AND NOT cpu STREQUAL "X86_64")
        message(FATAL_ERROR "Use ALPHA_CPU=DEFAULT or X86_64 with ALPHA_SIMD=OFF")
    endif()
    set(${out} "${options}" PARENT_SCOPE)
endfunction()

function(alpha_desktop_parallel_lto target)
    if(NOT ALPHA_FAST_LINKER OR NOT CMAKE_HOST_WIN32 OR NOT MINGW OR CMAKE_CROSSCOMPILING
            OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR NOT CMAKE_GENERATOR STREQUAL "Ninja"
            OR NOT CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
        return()
    endif()
    string(TOUPPER "${CMAKE_BUILD_TYPE}" config)
    get_target_property(ipo "${target}" "INTERPROCEDURAL_OPTIMIZATION_${config}")
    get_target_property(launcher "${target}" CXX_LINKER_LAUNCHER)
    if(NOT ipo OR launcher)
        return()
    endif()
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/host-tools/WindowsLTO.cmake")
    ProcessorCount(cores)
    cmake_host_system_information(RESULT memory QUERY TOTAL_PHYSICAL_MEMORY)
    alpha_windows_lto_jobs(jobs "${cores}" "${memory}")
    if(jobs LESS 2)
        return()
    endif()
    alpha_windows_lto_make(make "${CMAKE_SOURCE_DIR}/build/tools/windows")
    if(NOT make)
        message(STATUS "${target}: native GNU Make unavailable, using serial LTO")
        return()
    endif()
    message(STATUS "${target}: parallel LTO with up to ${jobs} jobs")
    set_property(TARGET "${target}" PROPERTY CXX_LINKER_LAUNCHER
        "${CMAKE_COMMAND}" -E env "MAKE=\"${make}\"" MAKESHELL=cmd.exe --unset=MAKEFLAGS --unset=MFLAGS --)
    target_link_options("${target}" PRIVATE "-flto=${jobs}")
endfunction()

function(alpha_desktop_apply_optimization target)

    if(NOT TARGET "${target}")
        return()
    endif()

    get_target_property(imported "${target}" IMPORTED)
    get_target_property(type "${target}" TYPE)

    if(imported)
        return()
    endif()

    # Consumers of an installed SDK opt in per game, without changing the
    # flags of other executables in a project using find_package().
    if(TARGET Alpha::Engine)
        get_target_property(installed Alpha::Engine IMPORTED)
        if(installed)
            alpha_desktop_cpu(options)
            foreach(option IN LISTS options)
                target_compile_options("${target}" PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:${option}>")
            endforeach()
        endif()
    endif()

    if(type MATCHES "^(SHARED|MODULE)_LIBRARY$"
       AND NOT ALPHA_LTO_DYNAMIC_MODULES)

        set_property(TARGET "${target}"
            PROPERTY ALPHA_DISABLE_LTO TRUE)

    endif()


    if(MINGW AND type MATCHES "^(SHARED|MODULE)_LIBRARY$")

        get_target_property(explicit_exports
            "${target}" ALPHA_EXPLICIT_EXPORTS)

        if(NOT explicit_exports)

            set_property(TARGET "${target}"
                PROPERTY ALPHA_DISABLE_LTO TRUE)

            message(STATUS
                "Alpha LTO: ${target} disabled until explicit export migration")

        endif()

    endif()

    if(ALPHA_LUA_HINTS)

        set_property(TARGET "${target}"
            PROPERTY ALPHA_DISABLE_LTO TRUE)

    endif()

    alpha_apply_optimization("${target}")

endfunction()

function(alpha_desktop_optimize_systems)

    get_target_property(systems AlphaSDK ALPHA_SYSTEMS)

    foreach(target IN LISTS systems)

        if(NOT TARGET "${target}")
            continue()
        endif()

        get_target_property(real "${target}" ALIASED_TARGET)

        if(real)
            set(target "${real}")
        endif()

        alpha_desktop_apply_optimization("${target}")

    endforeach()

endfunction()
