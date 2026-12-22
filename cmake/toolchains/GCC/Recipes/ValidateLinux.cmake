include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/../Capabilities.cmake")

function(alpha_validate_gnu_linux prefix out)
    set(${out} FALSE PARENT_SCOPE)

    if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        return()
    endif()

    set(cxx "${prefix}/bin/${T_TRIPLE}-g++")

    if(NOT EXISTS "${cxx}")
        set(cxx "${prefix}/bin/g++")
    endif()

    if(NOT EXISTS "${cxx}")
        message(STATUS "Missing C++ compiler")
        return()
    endif()

    set(launcher
        "${CMAKE_COMMAND}" -E env
        --unset=LD_LIBRARY_PATH
        --unset=GCC_EXEC_PREFIX
        --unset=COMPILER_PATH
        --unset=LIBRARY_PATH
        --unset=CPATH
        --unset=CPLUS_INCLUDE_PATH
    )

    execute_process(
        COMMAND ${launcher} "${cxx}" -dumpmachine
        OUTPUT_VARIABLE target
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE status
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0" OR
       NOT target STREQUAL T_TRIPLE)
        return()
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}" -dumpfullversion
        OUTPUT_VARIABLE version
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE status
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0" OR
       NOT version VERSION_EQUAL T_VERSION)
        return()
    endif()

    string(RANDOM LENGTH 16 token)

    set(work
        "${CMAKE_CURRENT_BINARY_DIR}/alpha-linux-probe-${token}")

    file(MAKE_DIRECTORY "${work}")

    set(flags
        -std=c++26
        -freflection
        -O2
    )

    set(libraries)

    if(target STREQUAL "mipsel-none-elf")
        set(headers
            "${prefix}/runtime/include/c++/${version}")

        foreach(path IN ITEMS
            "${headers}/meta"
            "${headers}/format"
            "${headers}/${target}/bits/c++config.h"
            "${prefix}/runtime/lib/libstdc++.a"
            "${prefix}/runtime/lib/libsupc++.a"
        )
            if(NOT EXISTS "${path}")
                message(STATUS "Missing PS1 component: ${path}")
                return()
            endif()
        endforeach()

        file(WRITE "${work}/main.cpp" [=[
#include <meta>
#include <array>
#include <cstdint>

struct Record
{
    int value;
};

constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(
        ^^Record,
        std::meta::access_context::unchecked()
    )
);

static_assert(members.size() == 1);
static_assert(Record{42}.[:members[0]:] == 42);

volatile std::uint64_t numerator = 10000000000ULL;
volatile std::uint64_t denominator = 17;
volatile std::uint64_t result;

volatile double a = 10.0;
volatile double b = 3.0;
volatile double c;

extern "C" void _start()
{
    result = numerator / denominator;
    c = a / b;

    for (;;)
    {
    }
}
]=])

        list(APPEND flags
            -ffreestanding
            -fno-exceptions
            -fno-rtti
            -fno-pic
            -fno-stack-protector
            -fno-unwind-tables
            -fno-asynchronous-unwind-tables
            -march=r3000
            -mtune=r3000
            -mabi=32
            -msoft-float
            -mno-mt
            -mno-llsc
            -mno-abicalls
            -G0
            -nostdinc++
            "-I${headers}"
            "-I${headers}/${target}"
            "-I${prefix}/runtime/include/libpsn00b"
            -nostdlib
            -nostartfiles
            -Wl,--fatal-warnings
            -Wl,-Ttext=0x80010000
            -Wl,-e,_start
        )

        set(libraries
            -Wl,--start-group
            "${prefix}/runtime/lib/libstdc++.a"
            "${prefix}/runtime/lib/libsupc++.a"
            -lgcc
            -Wl,--end-group
        )

        set(program probe.elf)

    elseif(target MATCHES "-linux-gnu$" OR
           target MATCHES "-mingw32$")

        file(WRITE "${work}/main.cpp" [=[
#include <meta>
#include <atomic>
#include <thread>
#include <format>
#include <iostream>
#include <filesystem>
#include <vector>
#include <stdexcept>

struct Record
{
    int value;
};

constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(
        ^^Record,
        std::meta::access_context::unchecked()
    )
);

static_assert(members.size() == 1);
static_assert(Record{42}.[:members[0]:] == 42);

int main()
{
    std::atomic<int> result{0};

    {
        std::jthread worker([&]
        {
            std::vector<int> values{10, 20, 12};

            for (int value : values)
                result.fetch_add(value);
        });
    }

    std::filesystem::path path("alphaengine/test");

    try
    {
        throw std::runtime_error("validation");
    }
    catch (const std::exception&)
    {
        std::cout << std::format(
            "AlphaEngine: {}, {}\n",
            result.load(),
            path.filename().string()
        );
    }

    return result.load() == 42 ? 0 : 1;
}
]=])

        list(APPEND flags
            -static-libgcc
            -static-libstdc++
        )

        if(target MATCHES "-linux-gnu$")
            alpha_linux_multiarch_flags("${cxx}" multiarch)
            list(APPEND flags -pthread ${multiarch})
        endif()

        if(target MATCHES "-mingw32$")
            set(program probe.exe)
        else()
            set(program probe.elf)
        endif()

    else()
        return()
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}"
            ${flags}
            "${work}/main.cpp"
            ${libraries}
            -o "${work}/${program}"
        WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        TIMEOUT 180
    )

    if(NOT status STREQUAL "0")
        message(STATUS "Compilation failed:\n${errors}")
        message(STATUS "Probe retained: ${work}")
        return()
    endif()

    if(NOT EXISTS "${work}/${program}")
        return()
    endif()

    set(objdump "${prefix}/bin/${target}-objdump")

    if(NOT EXISTS "${objdump}")
        if(target MATCHES "-linux-gnu$")
            find_program(objdump_system NAMES objdump REQUIRED)
            set(objdump "${objdump_system}")
        else()
            return()
        endif()
    endif()

    execute_process(
        COMMAND "${objdump}" -f "${work}/${program}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE description
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0")
        return()
    endif()

    if(target STREQUAL "mipsel-none-elf")
        if(NOT description MATCHES "elf32")
            return()
        endif()

        execute_process(
            COMMAND "${prefix}/bin/${target}-readelf"
                -h -A "${work}/${program}"
            RESULT_VARIABLE status
            OUTPUT_VARIABLE attributes
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR
           NOT attributes MATCHES "MIPS1" OR
           NOT attributes MATCHES "Soft float")
            message(STATUS "Invalid PS1 ABI:\n${attributes}")
            return()
        endif()

        execute_process(
            COMMAND "${prefix}/bin/${target}-nm"
                -u "${work}/${program}"
            RESULT_VARIABLE status
            OUTPUT_VARIABLE undefined
            OUTPUT_STRIP_TRAILING_WHITESPACE
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR undefined)
            message(STATUS "Undefined symbols: ${undefined}")
            return()
        endif()

    elseif(target MATCHES "-mingw32$")
        if(NOT description MATCHES "pei-x86-64")
            return()
        endif()

        message(STATUS "Windows PE32+ compile/link: PASS")

    else()
        if(NOT description MATCHES "elf64-x86-64")
            return()
        endif()

        execute_process(
            COMMAND ${launcher} "${work}/${program}"
            RESULT_VARIABLE status
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0")
            message(STATUS "Linux execution failed")
            return()
        endif()
    endif()

    if(T_LTO OR ALPHA_CANADIAN_LTO)

        set(probe_args)

        if(launcher)
            list(APPEND probe_args LAUNCHER ${launcher})
        endif()

        foreach(mode IN ITEMS SLIM FAT FAT-NOLTO)

            alpha_gcc_probe_lto(lto_valid
                COMPILER "${cxx}"
                WORK "${work}/lto-${mode}"
                MODE "${mode}"
                ${probe_args}
            )

            if(NOT lto_valid)

                message(STATUS
                    "Required LTO capability failed: ${mode}")

                message(STATUS
                    "Probe retained: ${work}/lto-${mode}")

                return()

            endif()

        endforeach()

    endif()

    file(REMOVE_RECURSE "${work}")

    message(STATUS
        "Linux-hosted compiler validated: ${target} ${version}")

    set(${out} TRUE PARENT_SCOPE)
endfunction()
