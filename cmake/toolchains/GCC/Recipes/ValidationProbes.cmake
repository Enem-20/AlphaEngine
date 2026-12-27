include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../Capabilities.cmake")

function(alpha_ps1_validation_probe work prefix headers target flags)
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
    set(flags "${flags}" PARENT_SCOPE)
    set(libraries "${libraries}" PARENT_SCOPE)
endfunction()

function(alpha_desktop_validation_probe work flags)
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
    set(flags "${flags}" PARENT_SCOPE)
endfunction()

function(alpha_validate_lto_modes out compiler work)
    set(${out} FALSE PARENT_SCOPE)
    set(probe_args)
    if(ARGN)
        list(APPEND probe_args LAUNCHER ${ARGN})
    endif()
    foreach(mode IN ITEMS SLIM FAT FAT-NOLTO)
        alpha_gcc_probe_lto(valid
            COMPILER "${compiler}"
            WORK "${work}/lto-${mode}"
            MODE "${mode}"
            ${probe_args}
        )
        if(NOT valid)
            message(STATUS "Required LTO capability failed: ${mode}")
            message(STATUS "Probe retained: ${work}/lto-${mode}")
            return()
        endif()
    endforeach()
    set(${out} TRUE PARENT_SCOPE)
endfunction()
