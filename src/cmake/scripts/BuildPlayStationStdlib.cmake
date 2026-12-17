set(work "${root}/stdlib-obj")
file(MAKE_DIRECTORY "${work}/libgcc")
file(COPY_FILE "${root}/gcc-${version}/libgcc/unwind-generic.h" "${work}/libgcc/unwind.h")
set(ENV{PATH} "${prefix}/bin:$ENV{PATH}")
set(ENV{CC} "${prefix}/bin/${target}-gcc")
set(ENV{CXX} "${compiler}")
set(ENV{CFLAGS} "-B${ps1_root}/${target}/bin/ -Os -g0 -ffreestanding -fno-builtin -msoft-float -march=r3000 -mtune=r3000 -mabi=32 -mno-mt -mno-llsc -G8 -fno-pic -mno-abicalls -mgpopt -mno-extern-sdata -ffunction-sections -fdata-sections")
set(ENV{CXXFLAGS} "$ENV{CFLAGS} -fno-exceptions -fcheck-new -fno-rtti -fno-unwind-tables -fno-threadsafe-statics -fno-use-cxa-atexit -idirafter ${work}/libgcc")
set(ENV{LDFLAGS} "-nostdlib")
set(source "${root}/gcc-${version}/libstdc++-v3")
gcc_step(stdlib-configure "${source}/configure"
    ac_cv_func_fcntl=no ac_cv_func_getexecname=no "--host=${target}" "--target=${target}" "--prefix=${stdlib}"
    --disable-hosted-libstdcxx --disable-libstdcxx-backtrace --disable-libstdcxx-threads --disable-shared
    --disable-multilib --disable-libstdcxx-pch --disable-nls --disable-tls --with-newlib
    --enable-libstdcxx-dual-abi --with-default-libstdcxx-abi=new --disable-libstdcxx-verbose --disable-libstdcxx-filesystem-ts
    --disable-werror --with-gnu-ld)
gcc_step(stdlib-build "${make_tool}" "-j${ALPHA_PS1_GCC_JOBS}")
gcc_step(stdlib-install "${make_tool}" install)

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
