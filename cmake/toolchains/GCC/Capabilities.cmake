include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Multiarch.cmake")

function(alpha_gcc_find_companion out compiler triple tool)

    get_filename_component(bin "${compiler}" DIRECTORY)

    set(suffix "")

    if(compiler MATCHES "[.]exe$")
        set(suffix ".exe")
    endif()

    foreach(candidate IN ITEMS
        "${bin}/${triple}-${tool}${suffix}"
        "${bin}/${tool}${suffix}"
    )
        if(EXISTS "${candidate}"
           AND NOT IS_DIRECTORY "${candidate}")

            set(${out} "${candidate}" PARENT_SCOPE)
            return()

        endif()
    endforeach()

    set(${out} "" PARENT_SCOPE)

endfunction()

function(alpha_gcc_probe_command out)

    cmake_parse_arguments(
        PARSE_ARGV 1 P
        ""
        "WORK;LOG"
        "COMMAND"
    )

    execute_process(
        COMMAND ${P_COMMAND}
        WORKING_DIRECTORY "${P_WORK}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        TIMEOUT 180
    )

    file(APPEND "${P_LOG}"
        "Command: ${P_COMMAND}\n"
        "Status: ${status}\n"
        "${output}\n${errors}\n"
    )

    if(status STREQUAL "0")
        set(${out} TRUE PARENT_SCOPE)
    else()
        set(${out} FALSE PARENT_SCOPE)
    endif()

endfunction()

function(alpha_gcc_probe_lto out)

    cmake_parse_arguments(
        PARSE_ARGV 1 P
        ""
        "COMPILER;WORK;SYSROOT;MODE"
        "LAUNCHER;FLAGS"
    )

    set(${out} FALSE PARENT_SCOPE)

    if(P_UNPARSED_ARGUMENTS OR P_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid GCC capability request")
    endif()

    if(NOT EXISTS "${P_COMPILER}")
        message(FATAL_ERROR "Missing GCC: ${P_COMPILER}")
    endif()

    if(NOT IS_ABSOLUTE "${P_WORK}")
        message(FATAL_ERROR "Absolute probe directory required")
    endif()

    if(NOT P_MODE)
        set(P_MODE SLIM)
    endif()

    if(NOT P_MODE MATCHES "^(SLIM|FAT|FAT-NOLTO)$")
        message(FATAL_ERROR "Invalid LTO probe mode")
    endif()

    execute_process(
        COMMAND ${P_LAUNCHER} "${P_COMPILER}" -dumpmachine
        RESULT_VARIABLE status
        OUTPUT_VARIABLE triple
        OUTPUT_STRIP_TRAILING_WHITESPACE
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0")
        return()
    endif()

    foreach(tool IN ITEMS gcc-ar gcc-ranlib)

        alpha_gcc_find_companion(
            executable
            "${P_COMPILER}"
            "${triple}"
            "${tool}"
        )

        if(NOT executable)
            message(STATUS "Missing GCC companion: ${tool}")
            return()
        endif()

        if(tool STREQUAL "gcc-ar")
            set(ar "${executable}")
        else()
            set(ranlib "${executable}")
        endif()

    endforeach()

    file(MAKE_DIRECTORY "${P_WORK}")

    file(LOCK "${P_WORK}/lock"
        GUARD FUNCTION
        TIMEOUT 600
    )

    set(log "${P_WORK}/probe.log")

    file(WRITE "${log}"
        "GCC: ${P_COMPILER}\n"
        "Target: ${triple}\n"
        "Mode: ${P_MODE}\n"
    )

    file(REMOVE
        "${P_WORK}/library.o"
        "${P_WORK}/main.o"
        "${P_WORK}/libprobe.a"
        "${P_WORK}/probe.elf"
        "${P_WORK}/probe.exe"
    )

    file(WRITE "${P_WORK}/library.cpp" [=[
extern "C" int alpha_lto_calculate(int value)
{
    return value * 7 + 3;
}
]=])

    file(WRITE "${P_WORK}/main.cpp" [=[
extern "C" int alpha_lto_calculate(int);

volatile int result;

#ifdef ALPHA_PS1_PROBE

extern "C" void _start()
{
    result = alpha_lto_calculate(5);

    for (;;)
    {
    }
}

#else

int main()
{
    result = alpha_lto_calculate(5);
    return result == 38 ? 0 : 1;
}

#endif
]=])

    set(common -O2 ${P_FLAGS})
    set(link_flags)

    if(P_SYSROOT)
        list(APPEND common "--sysroot=${P_SYSROOT}")
    elseif(triple MATCHES "^x86_64-.*linux-gnu$" AND NOT P_COMPILER MATCHES "[.]exe$")
        alpha_linux_multiarch_flags("${P_COMPILER}" multiarch)
        list(APPEND common ${multiarch})
    endif()

    if(triple STREQUAL "mipsel-none-elf")

        list(APPEND common
            -DALPHA_PS1_PROBE=1
            -march=r3000
            -mtune=r3000
            -mabi=32
            -msoft-float
            -mno-abicalls
            -mno-llsc
            -mno-mt
            -G0
            -ffreestanding
            -fno-pic
            -fno-exceptions
            -fno-rtti
            -fno-stack-protector
            -fno-unwind-tables
            -fno-asynchronous-unwind-tables
        )

        list(APPEND link_flags
            -nostdlib
            -nostartfiles
            -Wl,-Ttext=0x80010000
            -Wl,-e,_start
        )

    else()

        list(APPEND link_flags
            -static-libgcc
            -static-libstdc++
        )

    endif()

    set(object_flag -fno-fat-lto-objects)

    if(NOT P_MODE STREQUAL "SLIM")
        set(object_flag -ffat-lto-objects)
    endif()

    set(library_flags
        ${common}
        -flto
        -fuse-linker-plugin
        "${object_flag}"
    )

    set(consumer_flags ${library_flags})

    if(P_MODE STREQUAL "FAT-NOLTO")
        set(consumer_flags
            ${common}
            -fno-lto
            -fno-use-linker-plugin
        )
    endif()

    alpha_gcc_probe_command(valid
        WORK "${P_WORK}"
        LOG "${log}"
        COMMAND
            ${P_LAUNCHER}
            "${P_COMPILER}"
            ${library_flags}
            -c library.cpp
            -o library.o
    )

    if(NOT valid)
        return()
    endif()

    alpha_gcc_probe_command(valid
        WORK "${P_WORK}"
        LOG "${log}"
        COMMAND
            ${P_LAUNCHER}
            "${ar}"
            rcs libprobe.a library.o
    )

    if(NOT valid)
        return()
    endif()

    alpha_gcc_probe_command(valid
        WORK "${P_WORK}"
        LOG "${log}"
        COMMAND
            ${P_LAUNCHER}
            "${ranlib}"
            libprobe.a
    )

    if(NOT valid)
        return()
    endif()

    alpha_gcc_probe_command(valid
        WORK "${P_WORK}"
        LOG "${log}"
        COMMAND
            ${P_LAUNCHER}
            "${P_COMPILER}"
            ${consumer_flags}
            -c main.cpp
            -o main.o
    )

    if(NOT valid)
        return()
    endif()

    set(program probe.elf)

    if(triple MATCHES "-mingw32$")
        set(program probe.exe)
    endif()

    alpha_gcc_probe_command(valid
        WORK "${P_WORK}"
        LOG "${log}"
        COMMAND
            ${P_LAUNCHER}
            "${P_COMPILER}"
            ${consumer_flags}
            ${link_flags}
            -v
            main.o
            libprobe.a
            -o "${program}"
    )

    if(NOT valid OR NOT EXISTS "${P_WORK}/${program}")
        return()
    endif()

    file(READ "${log}" report)

    string(REGEX MATCH
        "lto1([.]exe)?[ \t\r\n\"]"
        invocation
        "${report}"
    )

    if(P_MODE STREQUAL "FAT-NOLTO")

        if(invocation)
            message(STATUS "Unexpected LTO frontend invocation")
            return()
        endif()

    elseif(NOT invocation)

        message(STATUS "LTO frontend invocation missing")
        return()

    endif()

    set(ALPHA_GCC_PROBE_AR "${ar}" PARENT_SCOPE)
    set(ALPHA_GCC_PROBE_RANLIB "${ranlib}" PARENT_SCOPE)
    set(ALPHA_GCC_PROBE_TARGET "${triple}" PARENT_SCOPE)
    set(ALPHA_GCC_PROBE_PROGRAM
        "${P_WORK}/${program}" PARENT_SCOPE)

    set(${out} TRUE PARENT_SCOPE)

    message(STATUS
        "GCC capability ${triple}/${P_MODE}: PASS")

endfunction()
