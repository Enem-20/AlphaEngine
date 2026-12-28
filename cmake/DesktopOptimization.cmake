include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Optimization.cmake")

option(ALPHA_LTO_DYNAMIC_MODULES
    "Enable LTO for dynamically loaded AlphaEngine modules" OFF)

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
