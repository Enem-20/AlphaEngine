include_guard(GLOBAL)

set(ALPHA_OPTIMIZATION "AUTO" CACHE STRING
    "AlphaEngine optimization profile")

set_property(CACHE ALPHA_OPTIMIZATION PROPERTY STRINGS
    AUTO DEBUG BALANCED SPEED SIZE)

set(ALPHA_LTO "AUTO" CACHE STRING
    "AlphaEngine link-time optimization mode")

set_property(CACHE ALPHA_LTO PROPERTY STRINGS
    AUTO ON OFF)

set(ALPHA_LTO_OBJECTS "SLIM" CACHE STRING
    "GCC LTO object format")

set_property(CACHE ALPHA_LTO_OBJECTS PROPERTY STRINGS
    SLIM FAT)

option(ALPHA_GCC_LOW_MEMORY "Reduce GCC memory use for LTO and AlphaPack" ON)
option(ALPHA_FAST_LINKER "Use native Linux LLD without LTO and parallel Windows editor LTO" ON)

include("${CMAKE_CURRENT_LIST_DIR}/toolchains/GCC/Capabilities.cmake")

function(alpha_gcc_memory_options out)
    if(ALPHA_GCC_LOW_MEMORY)
        set(${out} --param=ggc-min-expand=35 --param=ggc-min-heapsize=65536 PARENT_SCOPE)
    else()
        set(${out} "" PARENT_SCOPE)
    endif()
endfunction()

function(alpha_probe_lto out)

    set(${out} FALSE PARENT_SCOPE)

    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        return()
    endif()

    set(args)

    if(CMAKE_SYSROOT)
        list(APPEND args SYSROOT "${CMAKE_SYSROOT}")
    endif()

    if(CMAKE_CXX_COMPILER_ARG1)
        separate_arguments(
            compiler_args
            NATIVE_COMMAND
            "${CMAKE_CXX_COMPILER_ARG1}"
        )

        list(APPEND args FLAGS ${compiler_args})
    endif()

    alpha_gcc_probe_lto(valid
        COMPILER "${CMAKE_CXX_COMPILER}"
        WORK "${CMAKE_BINARY_DIR}/CMakeFiles/AlphaLTOProbe"
        MODE "${ALPHA_LTO_OBJECTS}"
        ${args}
    )

    if(NOT valid)
        message(STATUS "Alpha LTO capability probe failed")
        return()
    endif()

    set(ALPHA_LTO_AR
        "${ALPHA_GCC_PROBE_AR}" PARENT_SCOPE)

    set(ALPHA_LTO_RANLIB
        "${ALPHA_GCC_PROBE_RANLIB}" PARENT_SCOPE)

    set(${out} TRUE PARENT_SCOPE)

endfunction()

macro(alpha_initialize_optimization)

    string(TOUPPER "${ALPHA_OPTIMIZATION}" ALPHA_OPTIMIZATION)
    string(TOUPPER "${ALPHA_LTO}" ALPHA_LTO)
    string(TOUPPER "${ALPHA_LTO_OBJECTS}" ALPHA_LTO_OBJECTS)

    if(NOT ALPHA_OPTIMIZATION MATCHES
        "^(AUTO|DEBUG|BALANCED|SPEED|SIZE)$")
        message(FATAL_ERROR
            "Invalid ALPHA_OPTIMIZATION: ${ALPHA_OPTIMIZATION}")
    endif()

    if(NOT ALPHA_LTO MATCHES "^(AUTO|ON|OFF)$")
        message(FATAL_ERROR "Invalid ALPHA_LTO: ${ALPHA_LTO}")
    endif()

    if(NOT ALPHA_LTO_OBJECTS MATCHES "^(FAT|SLIM)$")
        message(FATAL_ERROR
            "Invalid ALPHA_LTO_OBJECTS: ${ALPHA_LTO_OBJECTS}")
    endif()

    set(ALPHA_TOOLCHAIN_LTO_VERIFIED FALSE)

    if(NOT ALPHA_LTO STREQUAL "OFF")
        alpha_probe_lto(ALPHA_TOOLCHAIN_LTO_VERIFIED)
    endif()

    if(ALPHA_LTO STREQUAL "ON" AND
       NOT ALPHA_TOOLCHAIN_LTO_VERIFIED)

        message(FATAL_ERROR
            "LTO was requested but the toolchain probe failed. "
            "See CMakeFiles/AlphaLTOProbe/*.log")

    endif()

    if(ALPHA_TOOLCHAIN_LTO_VERIFIED)

        foreach(lang IN ITEMS C CXX)
            if(CMAKE_HOST_WIN32 AND CMAKE_${lang}_COMPILER_ID STREQUAL "GNU")
                list(TRANSFORM CMAKE_${lang}_COMPILE_OPTIONS_IPO
                    REPLACE "^-flto(=(auto|jobserver))?$" "-flto=1")
            endif()

            set(CMAKE_${lang}_COMPILER_AR
                "${ALPHA_LTO_AR}")

            set(CMAKE_${lang}_COMPILER_RANLIB
                "${ALPHA_LTO_RANLIB}")
        endforeach()

    endif()

    set(ALPHA_NATIVE_LLD FALSE)
    if(ALPHA_FAST_LINKER AND NOT CMAKE_CROSSCOMPILING AND
       CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND
       NOT DEFINED CMAKE_LINKER_TYPE)
        find_program(alpha_native_lld NAMES ld.lld NO_CACHE)
        if(alpha_native_lld)
            file(TIMESTAMP "${alpha_native_lld}" alpha_lld_timestamp UTC)
            string(SHA256 alpha_lld_probe
                "${CMAKE_CXX_COMPILER}|${alpha_native_lld}|${alpha_lld_timestamp}")
            include(CheckLinkerFlag)
            check_linker_flag(CXX
                "-fuse-ld=lld;-Wl,--dependency-file,${CMAKE_BINARY_DIR}/CMakeFiles/AlphaLLD.d"
                "ALPHA_NATIVE_LLD_${alpha_lld_probe}")
            if(ALPHA_NATIVE_LLD_${alpha_lld_probe})
                set(ALPHA_NATIVE_LLD TRUE)
                message(STATUS "Alpha linker: LLD for native Linux links without LTO")
            endif()
        endif()
    endif()

    message(STATUS "===== Alpha optimization policy =====")
    message(STATUS "Profile: ${ALPHA_OPTIMIZATION}")
    message(STATUS "LTO mode: ${ALPHA_LTO}")
    message(STATUS "LTO verified: ${ALPHA_TOOLCHAIN_LTO_VERIFIED}")
    message(STATUS "LTO objects: ${ALPHA_LTO_OBJECTS}")

endmacro()

function(alpha_apply_optimization target)

    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Unknown target: ${target}")
    endif()

    get_target_property(type "${target}" TYPE)
    get_target_property(imported "${target}" IMPORTED)
    get_target_property(alias "${target}" ALIASED_TARGET)
    get_target_property(applied "${target}" ALPHA_OPTIMIZATION_APPLIED)

    if(imported OR alias OR applied)
        return()
    endif()

    if(NOT type MATCHES
        "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
        return()
    endif()

    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        return()
    endif()

    if(ALPHA_OPTIMIZATION STREQUAL "AUTO")

        # The installed SDK and in-tree games both import psn00bsdk.
        # Keep hot loops at -O2 but limit code duplication in the final
        # link. Libraries still use the smaller size-oriented profile.
        if(TARGET psn00bsdk AND type STREQUAL "EXECUTABLE")
            set(release -O2 --param=inline-unit-growth=5 -finline-limit=50)
        elseif(ALPHA_PLATFORM STREQUAL "PS1" OR
           ALPHA_MANAGED_TARGET STREQUAL "ps1-mipsel")
            set(release -Os)
        else()
            set(release -O2)
        endif()

        set(debug -Og)
        set(relwithdebinfo -O2)
        set(minsizerel -Os)

    else()

        if(ALPHA_OPTIMIZATION STREQUAL "DEBUG")
            set(flag -Og)
        elseif(ALPHA_OPTIMIZATION STREQUAL "BALANCED")
            set(flag -O2)
        elseif(ALPHA_OPTIMIZATION STREQUAL "SPEED")
            set(flag -O3)
        elseif(ALPHA_OPTIMIZATION STREQUAL "SIZE")
            set(flag -Os)
        endif()

        set(debug "${flag}")
        set(release "${flag}")
        set(relwithdebinfo "${flag}")
        set(minsizerel "${flag}")

    endif()

    foreach(config IN ITEMS
        Debug Release RelWithDebInfo MinSizeRel)

        string(TOLOWER "${config}" key)

        target_compile_options("${target}" PRIVATE
            "$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:${config}>>:${${key}}>")

        if(type MATCHES
            "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)$")

            target_link_options("${target}" PRIVATE
                "$<$<CONFIG:${config}>:${${key}}>")

        endif()

    endforeach()

    set(ipo FALSE)

    if(ALPHA_TOOLCHAIN_LTO_VERIFIED AND
       NOT ALPHA_LTO STREQUAL "OFF")
        set(ipo TRUE)
    endif()

    get_target_property(disable_lto
        "${target}" ALPHA_DISABLE_LTO)

    if(disable_lto)
        set(ipo FALSE)
    endif()

    set_target_properties("${target}" PROPERTIES
        INTERPROCEDURAL_OPTIMIZATION FALSE
        INTERPROCEDURAL_OPTIMIZATION_DEBUG FALSE
        INTERPROCEDURAL_OPTIMIZATION_RELEASE "${ipo}"
        INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO "${ipo}"
        INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL "${ipo}"
    )

    if(ipo)

        get_target_property(require_native "${target}" ALPHA_REQUIRE_NATIVE_OBJECTS)
        if(require_native OR ALPHA_LTO_OBJECTS STREQUAL "FAT")
            set(object_flag -ffat-lto-objects)
        else()
            set(object_flag -fno-fat-lto-objects)
        endif()

        set(ipo_config "$<CONFIG:Release,RelWithDebInfo,MinSizeRel>")
        set(ipo_compile "$<AND:$<COMPILE_LANGUAGE:C,CXX>,${ipo_config}>")
        alpha_gcc_memory_options(gc)
        target_compile_options("${target}" PRIVATE "$<${ipo_compile}:${object_flag};${gc}>")

    endif()

    if(type MATCHES
        "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)$")

        if(ALPHA_NATIVE_LLD)
            get_property(linker_override TARGET "${target}" PROPERTY LINKER_TYPE SET)
            if(NOT linker_override)
                if(ipo)
                    target_link_options("${target}" PRIVATE
                        "$<$<NOT:${ipo_config}>:-fuse-ld=lld>")
                else()
                    target_link_options("${target}" PRIVATE -fuse-ld=lld)
                endif()
            endif()
        endif()

        if(ipo)

            target_link_options("${target}" PRIVATE
                "$<${ipo_config}:${gc}>"
                "$<$<NOT:${ipo_config}>:-fno-lto>"
                "$<$<NOT:${ipo_config}>:-fno-use-linker-plugin>")

        else()

            target_link_options("${target}" PRIVATE
                -fno-lto
                -fno-use-linker-plugin)

        endif()

    endif()

    set_property(TARGET "${target}"
        PROPERTY ALPHA_OPTIMIZATION_APPLIED TRUE)

    message(STATUS
        "Alpha optimization: ${target}, release=${release}, IPO=${ipo}")

endfunction()
