include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/../../Capabilities.cmake")

function(alpha_canadian_validate prefix out)
    set(${out} FALSE PARENT_SCOPE)

    cmake_parse_arguments(
        PARSE_ARGV 2 V
        ""
        "TARGET;VERSION"
        ""
    )

    if(V_UNPARSED_ARGUMENTS OR V_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Canadian validation request")
    endif()

    if(NOT V_TARGET OR NOT V_VERSION)
        message(FATAL_ERROR "TARGET and VERSION are required")
    endif()

    set(launcher)

    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        find_program(wine_tool NAMES wine64 wine NO_CACHE)

        if(NOT wine_tool)
            message(STATUS "Wine is required for Canadian validation")
            return()
        endif()

        set(launcher "${wine_tool}")

    elseif(NOT CMAKE_HOST_WIN32)
        message(STATUS "Unsupported validation host")
        return()
    endif()

    foreach(tool IN ITEMS gcc g++ as ld ar nm ranlib objdump readelf)
        set(path "${prefix}/bin/${V_TARGET}-${tool}.exe")

        if(NOT EXISTS "${path}")
            message(STATUS "Missing compiler component: ${path}")
            return()
        endif()
    endforeach()

    set(cxx "${prefix}/bin/${V_TARGET}-g++.exe")

    foreach(driver IN ITEMS gcc g++)
        set(executable "${prefix}/bin/${V_TARGET}-${driver}.exe")

        execute_process(
            COMMAND ${launcher} "${executable}" -dumpmachine
            OUTPUT_VARIABLE machine
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE status
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR
           NOT machine STREQUAL V_TARGET)
            message(STATUS "Invalid compiler target: ${machine}")
            return()
        endif()

        execute_process(
            COMMAND ${launcher} "${executable}" -dumpfullversion
            OUTPUT_VARIABLE version
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE status
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR
           NOT version VERSION_EQUAL V_VERSION)
            message(STATUS "Invalid compiler version: ${version}")
            return()
        endif()
    endforeach()

    string(RANDOM LENGTH 16 token)

    set(work
        "${CMAKE_CURRENT_BINARY_DIR}/alpha-canadian-probe-${token}")

    file(MAKE_DIRECTORY "${work}")

    set(flags
        -std=c++26
        -freflection
        -O2
    )

    if(V_TARGET STREQUAL "mipsel-none-elf")
        set(headers "${prefix}/runtime/include/c++/${V_VERSION}")

        foreach(path IN ITEMS
            "${headers}/meta"
            "${headers}/${V_TARGET}/bits/c++config.h"
            "${prefix}/runtime/lib/libstdc++.a"
            "${prefix}/runtime/lib/libsupc++.a"
            "${prefix}/lib/gcc/${V_TARGET}/${V_VERSION}/libgcc.a"
        )
            if(NOT EXISTS "${path}")
                message(STATUS "Missing PS1 runtime: ${path}")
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
volatile double real_value = 10.0;
volatile double divisor = 3.0;

volatile std::uint64_t integer_result;
volatile double real_result;

extern "C" void _start()
{
    integer_result = numerator / denominator;
    real_result = real_value / divisor;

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
            "-I${headers}/${V_TARGET}"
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

    else()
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

        if(V_TARGET MATCHES "-linux-gnu$")
            list(APPEND flags -pthread)
        endif()

        if(V_TARGET MATCHES "-mingw32$")
            set(program probe.exe)
        else()
            set(program probe.elf)
        endif()

        set(libraries)
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}"
            ${flags}
            main.cpp
            ${libraries}
            -o "${program}"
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
        message(STATUS "Compiler produced no executable")
        return()
    endif()

    execute_process(
        COMMAND ${launcher}
            "${prefix}/bin/${V_TARGET}-objdump.exe"
            -f "${program}"
        WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE description
        ERROR_VARIABLE errors
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0")
        message(STATUS "Object format validation failed")
        return()
    endif()

    if(V_TARGET STREQUAL "mipsel-none-elf")
        if(NOT description MATCHES "elf32")
            message(STATUS "Expected ELF32 MIPS")
            return()
        endif()

        execute_process(
            COMMAND ${launcher}
                "${prefix}/bin/${V_TARGET}-readelf.exe"
                -h -A "${program}"
            WORKING_DIRECTORY "${work}"
            RESULT_VARIABLE status
            OUTPUT_VARIABLE attributes
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR
           NOT attributes MATCHES "MIPS" OR
           NOT attributes MATCHES "MIPS1" OR
           NOT attributes MATCHES "Soft float")
            message(STATUS "Unexpected PS1 ABI:\n${attributes}")
            return()
        endif()

        execute_process(
            COMMAND ${launcher}
                "${prefix}/bin/${V_TARGET}-nm.exe"
                -u "${program}"
            WORKING_DIRECTORY "${work}"
            RESULT_VARIABLE status
            OUTPUT_VARIABLE undefined
            OUTPUT_STRIP_TRAILING_WHITESPACE
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0" OR undefined)
            message(STATUS "Unresolved PS1 symbols: ${undefined}")
            return()
        endif()

    elseif(V_TARGET MATCHES "-mingw32$")
        if(NOT description MATCHES "pei-x86-64")
            message(STATUS "Expected Windows PE32+")
            return()
        endif()

        execute_process(
            COMMAND ${launcher} "${work}/${program}"
            WORKING_DIRECTORY "${work}"
            RESULT_VARIABLE status
            TIMEOUT 60
        )

        if(NOT status STREQUAL "0")
            message(STATUS "Windows runtime test failed")
            return()
        endif()

    elseif(V_TARGET MATCHES "-linux-gnu$")
        if(NOT description MATCHES "elf64-x86-64")
            message(STATUS "Expected Linux ELF64")
            return()
        endif()

        if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
            set(sysroot "${prefix}/${V_TARGET}/sysroot")
            set(loader "${sysroot}/lib64/ld-linux-x86-64.so.2")

            if(NOT EXISTS "${loader}")
                message(STATUS "Linux target loader missing")
                return()
            endif()

            set(libpath
                "${prefix}/${V_TARGET}/lib:${sysroot}/lib/x86_64-linux-gnu:${sysroot}/usr/lib/x86_64-linux-gnu")

            execute_process(
                COMMAND "${loader}"
                    --library-path "${libpath}"
                    "${work}/${program}"
                RESULT_VARIABLE status
                TIMEOUT 60
            )

            if(NOT status STREQUAL "0")
                message(STATUS "Linux runtime test failed")
                return()
            endif()
        endif()
    else()
        message(STATUS "Unsupported target: ${V_TARGET}")
        return()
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
        "Canadian compiler validated: ${V_TARGET} ${V_VERSION}")

    set(${out} TRUE PARENT_SCOPE)
endfunction()

function(alpha_validate_gnu_canadian prefix out)
    alpha_canadian_validate(
        "${prefix}" valid
        TARGET "${T_TRIPLE}"
        VERSION "${T_VERSION}"
    )

    set(${out} "${valid}" PARENT_SCOPE)
endfunction()
