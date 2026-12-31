cmake_minimum_required(VERSION 3.28)

# Freestanding 68000 C/C++ compiler. Use the repository's pinned GNU sources,
# with a private prefix and no dependency on an installed PS1 toolchain or libc.
get_filename_component(project "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT ALPHA_MEGADRIVE_GCC_ROOT)
    set(ALPHA_MEGADRIVE_GCC_ROOT "${project}/build/tools/megadrive/gcc16/install")
endif()
cmake_path(ABSOLUTE_PATH ALPHA_MEGADRIVE_GCC_ROOT NORMALIZE OUTPUT_VARIABLE prefix)
if("${ALPHA_MEGADRIVE_GCC_JOBS}" STREQUAL "")
    include("${project}/cmake/toolchains/BuildContext.cmake")
    alpha_toolchain_build_jobs(ALPHA_MEGADRIVE_GCC_JOBS MAX_JOBS 18 MEMORY_PER_JOB 1536)
elseif(NOT ALPHA_MEGADRIVE_GCC_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "ALPHA_MEGADRIVE_GCC_JOBS must be a positive integer")
endif()
set(jobs "${ALPHA_MEGADRIVE_GCC_JOBS}")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    include("${CMAKE_CURRENT_LIST_DIR}/WindowsMSYS.cmake")
    alpha_windows_msys(msys UCRT64)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "MSYSTEM=UCRT64"
        "ALPHA_MSYS_PROJECT=${project}" "ALPHA_MSYS_ROOT=${prefix}"
        "ALPHA_MSYS_SCRIPT=${CMAKE_CURRENT_LIST_FILE}" "ALPHA_MSYS_JOBS=${jobs}"
        "${msys}/usr/bin/bash.exe" --noprofile --norc -c [=[
            set -eu
            export PATH=/ucrt64/bin:/usr/bin:/bin
            cd "$(cygpath -u "$ALPHA_MSYS_PROJECT")"
            exec /usr/bin/cmake -DALPHA_MEGADRIVE_GCC_ROOT="$(cygpath -u "$ALPHA_MSYS_ROOT")" \
                -DALPHA_MEGADRIVE_GCC_JOBS="$ALPHA_MSYS_JOBS" -P "$(cygpath -u "$ALPHA_MSYS_SCRIPT")"
        ]=] COMMAND_ERROR_IS_FATAL ANY)
    return()
elseif(NOT CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|MSYS)$")
    message(FATAL_ERROR "Building Mega Drive GCC requires Linux or MSYS2")
endif()

set(target m68k-elf)
set(version 16.2.0)
if(prefix MATCHES "/install$")
    get_filename_component(root "${prefix}" DIRECTORY)
    set(work "${root}/work")
else()
    set(work "${prefix}.work")
endif()
foreach(path IN ITEMS "${prefix}" "${project}")
    if(path MATCHES "[ ;]")
        message(FATAL_ERROR "GNU toolchain build paths must not contain spaces or semicolons: ${path}")
    endif()
endforeach()

find_program(git_tool NAMES git REQUIRED)
find_program(make_tool NAMES gmake make REQUIRED)
find_program(bash_tool NAMES bash REQUIRED)
find_program(host_gcc NAMES gcc REQUIRED)
find_program(host_gxx NAMES g++ REQUIRED)
file(READ "${project}/cmake/toolchains/Toolchains.v2.lock.json" lock)
string(JSON manifest GET "${lock}" packages linux-x86_64 linux-x86_64 manifest)
string(JSON expected_version GET "${manifest}" version)
foreach(component IN ITEMS binutils gcc)
    set(source "${project}/external/submodules/others/${component}")
    if(NOT EXISTS "${source}/configure" OR NOT EXISTS "${source}/.git")
        message(FATAL_ERROR "Missing ${component} sources. Run git submodule update --init --recursive.")
    endif()
    string(JSON ${component}_revision GET "${manifest}" sources "${component}")
    execute_process(COMMAND "${git_tool}" -C "${source}" rev-parse HEAD OUTPUT_VARIABLE revision
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${git_tool}" -C "${source}" diff --quiet HEAD -- RESULT_VARIABLE dirty)
    if(NOT revision STREQUAL ${component}_revision OR NOT dirty STREQUAL "0")
        message(FATAL_ERROR "Expected clean ${component} revision ${${component}_revision} in ${source}")
    endif()
    set(${component}_source "${source}")
endforeach()
file(STRINGS "${gcc_source}/gcc/BASE-VER" actual_version LIMIT_COUNT 1)
if(NOT version STREQUAL expected_version OR NOT version STREQUAL actual_version)
    message(FATAL_ERROR "Mega Drive requires GCC ${version}, found ${actual_version}")
endif()
# GCC's optional download_prerequisites archives are ignored by Git. Compare
# any that are already present with checksums from the verified GCC revision.
file(STRINGS "${gcc_source}/contrib/prerequisites.sha512" checksums)
foreach(entry IN LISTS checksums)
    if(entry MATCHES "^([0-9a-f]+) +([^ /]+)$")
        set(expected_hash "${CMAKE_MATCH_1}")
        set(archive "${gcc_source}/${CMAKE_MATCH_2}")
        if(EXISTS "${archive}")
            file(SHA512 "${archive}" actual_hash)
            if(NOT actual_hash STREQUAL expected_hash)
                message(FATAL_ERROR "GCC prerequisite checksum mismatch: ${archive}")
            endif()
        endif()
    endif()
endforeach()

file(MAKE_DIRECTORY "${work}")
file(LOCK "${work}/build.lock" GUARD PROCESS TIMEOUT 7200)
set(exe "")
set(host_args)
set(gcc_host_args)
set(host_env)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    set(exe ".exe")
    set(host_args --build=x86_64-w64-mingw32 --host=x86_64-w64-mingw32)
    set(gcc_host_args --with-gmp=/ucrt64 --with-mpfr=/ucrt64 --with-mpc=/ucrt64
        --with-zstd=/ucrt64 --disable-win32-registry --disable-plugin)
    set(host_env "LDFLAGS=-static-libgcc -static-libstdc++" "GIT_CEILING_DIRECTORIES=${work}")
endif()
set(common ${host_args} "--target=${target}" "--prefix=${prefix}")
set(binutils_options ${common} --disable-nls --disable-werror --disable-gdb --disable-sim
    --disable-gprofng --disable-gprof --disable-shared --disable-multilib --without-debuginfod --without-zstd)
set(gcc_options ${common} ${gcc_host_args} "--with-build-time-tools=${prefix}/${target}/bin"
    --with-gnu-as --with-gnu-ld --with-newlib --without-headers --with-cpu=68000
    --enable-languages=c,c++,lto --enable-lto --enable-linker-plugin --enable-checking=release
    --disable-bootstrap --disable-multilib --disable-shared --disable-threads --disable-nls
    --disable-werror --disable-libssp --disable-libquadmath --disable-libatomic --disable-libgomp
    --disable-libsanitizer --disable-libitm --disable-libvtv --disable-libstdcxx --disable-libcc1
    --disable-analyzer --disable-fixincludes --without-isl)
set(binutils_flags "-O2 -g0")
# These switches affect only the host compiler executable, not generated 68000 code.
set(gcc_flags "-O1 -g0")
execute_process(COMMAND "${host_gxx}" --version OUTPUT_VARIABLE host_version COMMAND_ERROR_IS_FATAL ANY)
string(SHA256 key "${gcc_revision}|${binutils_revision}|${host_version}|${gcc_options}|${binutils_options}|${gcc_flags}|${binutils_flags}|${project}")
if(EXISTS "${work}/configuration")
    file(READ "${work}/configuration" previous)
    if(NOT previous STREQUAL key)
        message(FATAL_ERROR "Toolchain inputs changed. Choose a new ALPHA_MEGADRIVE_GCC_ROOT.")
    endif()
elseif(EXISTS "${prefix}/bin")
    message(FATAL_ERROR "Refusing to overwrite a toolchain without its matching work directory: ${prefix}")
endif()
file(WRITE "${work}/configuration" "${key}")
file(MAKE_DIRECTORY "${work}/binutils" "${work}/gcc" "${work}/logs" "${work}/probe")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
    include("${project}/cmake/toolchains/GCC/Recipes/Canadian/Compiler.cmake")
    if(NOT EXISTS "${work}/binutils-source")
        string(RANDOM LENGTH 12 token)
        alpha_windows_checkout_source("${binutils_source}" "${work}/binutils-${token}")
        file(RENAME "${work}/binutils-${token}" "${work}/binutils-source")
    endif()
    set(binutils_source "${work}/binutils-source")
    alpha_canadian_patch_gcc(gcc_source "${gcc_source}" "${work}"
        "${project}/cmake/toolchains/GCC/Recipes/Canadian/gcc-16.2-real192.patch")
endif()

function(step component name)
    set(log "${work}/logs/${component}-${name}.log")
    message(STATUS "Mega Drive ${component} ${name} (${log})")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        --unset=LD_LIBRARY_PATH --unset=GCC_EXEC_PREFIX --unset=COMPILER_PATH
        --unset=LIBRARY_PATH --unset=CPATH --unset=CPLUS_INCLUDE_PATH --unset=C_INCLUDE_PATH
        --unset=LDFLAGS --unset=MAKEFLAGS --unset=CPPFLAGS
        "LC_ALL=C" "CC=${host_gcc}" "CXX=${host_gxx}" "CFLAGS=${${component}_flags}"
        "CXXFLAGS=${${component}_flags}" "PATH=${prefix}/bin:$ENV{PATH}" ${host_env} ${ARGN}
        WORKING_DIRECTORY "${work}/${component}" OUTPUT_FILE "${log}" ERROR_FILE "${log}"
        RESULT_VARIABLE status)
    if(NOT status STREQUAL "0")
        file(SIZE "${log}" length)
        set(offset 0)
        if(length GREATER 5000)
            math(EXPR offset "${length} - 5000")
        endif()
        file(READ "${log}" tail OFFSET ${offset})
        message(FATAL_ERROR "Mega Drive ${component} ${name} failed, see ${log}\n${tail}")
    endif()
endfunction()

function(configure component)
    if(NOT EXISTS "${work}/${component}/Makefile")
        step("${component}" configure "${bash_tool}" "${${component}_source}/configure" ${${component}_options})
        return()
    endif()
    # Resume a complete GNU configure step after an interrupted make.
    file(STRINGS "${work}/${component}/Makefile" source REGEX "^srcdir = " LIMIT_COUNT 1)
    if(NOT source STREQUAL "srcdir = ${${component}_source}")
        message(FATAL_ERROR "Mismatched source directory for ${component}. Choose a new ALPHA_MEGADRIVE_GCC_ROOT.")
    endif()
    execute_process(COMMAND "${bash_tool}" ./config.status --config
        WORKING_DIRECTORY "${work}/${component}" OUTPUT_VARIABLE raw COMMAND_ERROR_IS_FATAL ANY)
    separate_arguments(configured UNIX_COMMAND "${raw}")
    foreach(option IN LISTS ${component}_options)
        if(NOT option IN_LIST configured)
            message(FATAL_ERROR "Missing ${option} in existing ${component} configuration.")
        endif()
    endforeach()
endfunction()

set(bin "${prefix}/bin/${target}")
set(rebuild_binutils FALSE)
foreach(tool IN ITEMS as ar ld objcopy objdump ranlib nm readelf size)
    if(NOT EXISTS "${bin}-${tool}${exe}")
        set(rebuild_binutils TRUE)
    endif()
endforeach()
if(rebuild_binutils OR NOT EXISTS "${work}/binutils/installed")
    configure(binutils)
    step(binutils build "${make_tool}" "-j${jobs}" all-binutils all-gas all-ld MAKEINFO=true)
    step(binutils install "${make_tool}" -j1 install-binutils install-gas install-ld MAKEINFO=true)
    file(TOUCH "${work}/binutils/installed")
endif()
set(libgcc "${prefix}/lib/gcc/${target}/${version}/libgcc.a")
if(NOT EXISTS "${work}/gcc/installed" OR NOT EXISTS "${libgcc}" OR NOT EXISTS "${bin}-gcc-ar${exe}"
        OR NOT EXISTS "${bin}-gcc${exe}" OR NOT EXISTS "${bin}-g++${exe}")
    configure(gcc)
    step(gcc plugin "${make_tool}" "-j${jobs}" all-lto-plugin MAKEINFO=true)
    step(gcc build "${make_tool}" "-j${jobs}" all-gcc MAKEINFO=true)
    step(gcc install "${make_tool}" -j1 install-gcc install-lto-plugin MAKEINFO=true)
    step(gcc libgcc "${make_tool}" "-j${jobs}" all-target-libgcc MAKEINFO=true)
    step(gcc install-libgcc "${make_tool}" -j1 install-target-libgcc MAKEINFO=true)
endif()
foreach(tool IN ITEMS gcc g++)
    foreach(field IN ITEMS machine fullversion)
        execute_process(COMMAND "${bin}-${tool}${exe}" "-dump${field}"
            OUTPUT_VARIABLE value OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        if((field STREQUAL "machine" AND NOT value STREQUAL target) OR
           (field STREQUAL "fullversion" AND NOT value STREQUAL version))
            message(FATAL_ERROR "Unexpected ${tool} ${field}: ${value}")
        endif()
    endforeach()
endforeach()

# Install the freestanding, header-only subset for the same target. Keep this
# separate from GCC proper so older compiler installs can upgrade in place.
set(headers "${prefix}/${target}/include/c++/${version}")
if(EXISTS "${headers}/type_traits" AND EXISTS "${headers}/new"
        AND EXISTS "${headers}/${target}/bits/c++config.h" AND EXISTS "${work}/stdlib/installed")
    file(READ "${work}/stdlib/installed" installed_meta)
else()
    file(MAKE_DIRECTORY "${work}/stdlib")
    set(std_env "${CMAKE_COMMAND}" -E env "CC=${bin}-gcc${exe}" "CXX=${bin}-g++${exe}"
        "CFLAGS=-ffreestanding -m68000" "CXXFLAGS=-ffreestanding -m68000 -fno-exceptions -fno-rtti"
        "CONFIG_SHELL=${bash_tool}")
    step(stdlib configure ${std_env} "${bash_tool}" "${gcc_source}/libstdc++-v3/configure"
        ac_cv_func_fcntl=no ac_cv_func_getexecname=no "--host=${target}" "--target=${target}"
        "--prefix=${prefix}/${target}" --disable-hosted-libstdcxx --disable-libstdcxx-backtrace
        --disable-libstdcxx-threads --disable-shared --disable-multilib --disable-libstdcxx-pch
        --disable-nls --disable-tls --with-newlib)
    step(stdlib build ${std_env} "${make_tool}" "-j${jobs}" -C include)
    step(stdlib install ${std_env} "${make_tool}" -C include install)
    step(stdlib support ${std_env} "${make_tool}" -C libsupc++ install-data)
endif()

# GCC's freestanding install omits <meta> and its constexpr string/vector
# dependencies. Reuse the header-only adaptations for the same pinned GCC,
# using the 68000 target's own configuration. No PS1 SDK or runtime is needed.
set(meta_recipe "${CMAKE_CURRENT_LIST_DIR}/PlayStationMeta.cmake")
file(SHA256 "${meta_recipe}" meta_revision)
if(NOT installed_meta STREQUAL meta_revision OR NOT EXISTS "${headers}/meta"
        OR NOT EXISTS "${headers}/string" OR NOT EXISTS "${headers}/vector")
    block()
        set(source "${gcc_source}/libstdc++-v3")
        include("${meta_recipe}")
    endblock()
    file(WRITE "${work}/stdlib/installed" "${meta_revision}")
endif()

# Exercise both front ends, the assembler, archive and LTO plugin, and the
# freestanding division helper from libgcc without depending on target libc.
file(WRITE "${work}/probe/function.c" [=[
#if !defined(__mc68000__) || __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__ || __STDC_HOSTED__
#error Expected freestanding big-endian Motorola 68000
#endif
int divide(int numerator, int denominator) { return numerator / denominator; }
]=])
file(WRITE "${work}/probe/main.cpp" [=[
#include <type_traits>
#include <new>
#include <bit>
#include <meta>
static_assert(!_GLIBCXX_HOSTED && std::endian::native == std::endian::big);
static_assert(sizeof(int) == 4 && sizeof(void*) == 4);
struct Record { int value = 42; };
constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^Record, std::meta::access_context::unchecked()));
static_assert(members.size() == 1 && std::meta::identifier_of(members[0]) == "value");
static_assert(Record{}.[:members[0]:] == 42);
extern "C" int divide(int, int);
extern "C" int probe(int a, int b) { return divide(a, b); }
]=])
file(WRITE "${work}/probe/start.s" ".text\n.global _start\n_start:\n  jmp probe\n")
set(flags -m68000 -Os -ffreestanding -flto)
step(probe c "${bin}-gcc${exe}" ${flags} -std=c23 -c function.c -o function.o)
step(probe cxx "${bin}-g++${exe}" ${flags} -std=c++26 -freflection -fno-exceptions -fno-rtti -c main.cpp -o main.o)
step(probe asm "${bin}-as${exe}" -m68000 start.s -o start.o)
step(probe archive "${bin}-gcc-ar${exe}" rcs functions.a function.o)
step(probe link "${bin}-g++${exe}" ${flags} -nostdlib -Wl,-e,_start -Wl,-Ttext,0x200
    start.o main.o functions.a -lgcc -o probe.elf)
step(probe binary "${bin}-objcopy${exe}" -O binary probe.elf probe.bin)
file(READ "${work}/probe/probe.elf" header HEX LIMIT 20)
file(SIZE "${work}/probe/probe.bin" size)
if(NOT header MATCHES "^7f454c460102" OR NOT header MATCHES "00020004$" OR size LESS 8)
    message(FATAL_ERROR "Invalid big-endian m68k executable in ${work}/probe")
endif()
file(TOUCH "${work}/gcc/installed")
message(STATUS "Mega Drive GCC ${version} for ${target} ready in ${prefix}")
