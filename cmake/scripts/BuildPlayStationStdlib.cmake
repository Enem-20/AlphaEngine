set(stdlib_revision "")
foreach(script BuildPlayStationStdlib.cmake PlayStationMeta.cmake PlayStationContainers.cmake
               PlayStationText.cmake PlayStationPrepare.cmake PlayStation16.patch
               PlayStationFilesystem.hpp.in PlayStationStreams.hpp.in)
    file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/${script}" recipe)
    string(APPEND stdlib_revision ":${recipe}")
endforeach()
if(EXISTS "${stdlib}/ready-${version}")
    file(READ "${stdlib}/ready-${version}" previous)
    set(valid TRUE)
    foreach(path IN ITEMS lib/libstdc++.a lib/libsupc++.a "include/c++/${version}/${target}/bits/c++config.h"
            "include/c++/${version}/meta" "include/c++/${version}/format" "include/c++/${version}/filesystem")
        if(NOT EXISTS "${stdlib}/${path}")
            set(valid FALSE)
        endif()
    endforeach()
    if(valid AND previous STREQUAL stdlib_revision)
        return()
    endif()
    file(REMOVE "${stdlib}/ready-${version}")
endif()

function(gcc_step step)
    set(log "${root}/${step}.log")
    message(STATUS "GCC ${version} ${step}, log at ${log}")
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${work}" OUTPUT_FILE "${log}" ERROR_FILE "${log}"
        RESULT_VARIABLE code)
    if(NOT code EQUAL 0)
        file(SIZE "${log}" length)
        if(length GREATER 3500)
            math(EXPR offset "${length} - 3500")
        else()
            set(offset 0)
        endif()
        file(READ "${log}" tail OFFSET ${offset})
        message(FATAL_ERROR "GCC ${step} failed (${code}), see ${log}\n${tail}")
    endif()
endfunction()

set(work "${root}/stdlib-obj")
# Regenerate libtool and its archives together when the recipe changes.
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}/libgcc")
file(COPY_FILE "${ALPHA_GCC_SOURCE}/libgcc/unwind-generic.h" "${work}/libgcc/unwind.h")
# Configure detects Bash's += syntax. Running its generated libtool with
# Ubuntu's /bin/sh (dash) silently produces empty libsupc++ archives.
set(ENV{CONFIG_SHELL} "${bash_tool}")
set(ENV{PATH} "${prefix}/bin:$ENV{PATH}")
set(ENV{CC} "${prefix}/bin/${target}-gcc${exe}")
set(ps1_ar "${prefix}/bin/${target}-ar${exe}")
set(ENV{CXX} "${compiler}")
set(ENV{CFLAGS} "-B${prefix}/${target}/bin/ -Os -g0 -ffreestanding -fno-builtin -msoft-float -march=r3000 -mtune=r3000 -mabi=32 -mno-mt -mno-llsc -G8 -fno-pic -mno-abicalls -mgpopt -mno-extern-sdata -ffunction-sections -fdata-sections")
set(ENV{CXXFLAGS} "$ENV{CFLAGS} -fno-exceptions -fcheck-new -fno-rtti -fno-unwind-tables -fno-threadsafe-statics -fno-use-cxa-atexit -idirafter ${work}/libgcc")
set(ENV{LDFLAGS} "-nostdlib")
set(source "${ALPHA_GCC_SOURCE}/libstdc++-v3")
gcc_step(stdlib-configure "${bash_tool}" "${source}/configure"
    ac_cv_func_fcntl=no ac_cv_func_getexecname=no "--host=${target}" "--target=${target}" "--prefix=${stdlib}"
    --disable-hosted-libstdcxx --disable-libstdcxx-backtrace --disable-libstdcxx-threads --disable-shared
    --disable-multilib --disable-libstdcxx-pch --disable-nls --disable-tls --with-newlib
    --enable-libstdcxx-dual-abi --with-default-libstdcxx-abi=new --disable-libstdcxx-verbose --disable-libstdcxx-filesystem-ts
    --disable-werror --with-gnu-ld)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    execute_process(COMMAND "${make_tool}" "-j${ALPHA_PS1_GCC_JOBS}"
        WORKING_DIRECTORY "${work}" OUTPUT_FILE "${root}/stdlib-build.log" ERROR_FILE "${root}/stdlib-build.log"
        RESULT_VARIABLE stdlib_status)
    if(NOT stdlib_status EQUAL 0)
        file(GLOB_RECURSE convenience "${work}/src/*/.libs/*convenience.la")
        set(empty_archives 0)
        foreach(metadata IN LISTS convenience)
            string(REGEX REPLACE "[.]la$" ".a" archive "${metadata}")
            if(NOT EXISTS "${archive}")
                execute_process(COMMAND "${ps1_ar}" rcs "${archive}" RESULT_VARIABLE ar_status)
                if(NOT ar_status EQUAL 0)
                    message(FATAL_ERROR "Could not create ${archive}; see ${root}/stdlib-build.log")
                endif()
                math(EXPR empty_archives "${empty_archives} + 1")
            endif()
        endforeach()
        if(NOT empty_archives)
            message(FATAL_ERROR "Windows libstdc++ build failed; see ${root}/stdlib-build.log")
        endif()
        gcc_step(stdlib-build-retry "${make_tool}" "-j${ALPHA_PS1_GCC_JOBS}")
    endif()
else()
    gcc_step(stdlib-build "${make_tool}" "-j${ALPHA_PS1_GCC_JOBS}")
endif()
gcc_step(stdlib-install "${make_tool}" install)
execute_process(COMMAND "${ps1_ar}" t "${stdlib}/lib/libsupc++.a"
    OUTPUT_VARIABLE members COMMAND_ERROR_IS_FATAL ANY)
if(NOT members MATCHES "eh_terminate[.]o")
    message(FATAL_ERROR "Incomplete PS1 libsupc++ archive. See ${root}/stdlib-build.log")
endif()

set(headers "${stdlib}/include/c++/${version}")
foreach(file binders.h formatfwd.h)
    file(COPY_FILE "${source}/include/bits/${file}" "${headers}/bits/${file}")
endforeach()
file(READ "${headers}/optional" optional)
set(format_kind "  template<typename _Tp>
    inline constexpr range_format
      format_kind<optional<_Tp>> = range_format::disabled;")
string(REPLACE "${format_kind}" "#if _GLIBCXX_HOSTED\n${format_kind}\n#endif" optional "${optional}")
file(WRITE "${headers}/optional" "${optional}")

include("${CMAKE_CURRENT_LIST_DIR}/PlayStationMeta.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PlayStationContainers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PlayStationText.cmake")
file(WRITE "${work}/check.cpp" [=[
#include <algorithm>
#include <array>
#include <expected>
#include <meta>
#include <charconv>
#include <chrono>
#include <format>
#include <filesystem>
#include <map>
#include <memory_resource>
#include <unordered_map>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
static_assert(!_GLIBCXX_HOSTED && _GLIBCXX_RELEASE == 16);
class Record { int value = 42; };
constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^Record, std::meta::access_context::unchecked()));
static_assert(members.size() == 1 && std::meta::identifier_of(members[0]) == "value");
static_assert(Record{}.[:members[0]:] == 42);
constexpr std::expected<int, const char*> minimum(std::span<int> values, std::string_view name) {
    if (values.empty() || name.empty()) return std::unexpected("empty");
    std::ranges::sort(values);
    std::optional<int> first = values.front();
    return *first;
}
static_assert([]{ std::array<int, 3> a{3, 1, 2}; return *minimum(a, "test") == 1; }());
]=])
separate_arguments(flags UNIX_COMMAND "$ENV{CXXFLAGS}")
gcc_step(stdlib-check "${compiler}" ${flags} -std=gnu++26 -freflection -nostdinc++
    "-I${headers}" "-I${headers}/${target}" "-I${ps1_root}/include/libpsn00b" -fsyntax-only check.cpp)
file(WRITE "${stdlib}/ready-${version}" "${stdlib_revision}")
