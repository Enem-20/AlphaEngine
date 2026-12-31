cmake_minimum_required(VERSION 3.28)

# Linux host, one private prefix per Android ABI. Example from the engine root:
# cmake -DARCH=armv7 -DNDK=/path/to/ndk -DOUT=build/android-gcc/armv7 -DJOBS=6 -P cmake/scripts/BuildAndroidGCC.cmake
# Use install/bin/<target>-g++ for compilation. The NDK driver links against Bionic and libc++.
if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" OR NOT NDK OR NOT OUT)
    message(FATAL_ERROR "Use Linux with -DARCH=armv7 or aarch64 -DNDK=<Android NDK> -DOUT=<build directory>")
endif()
if(ARCH STREQUAL "armv7")
    set(target arm-linux-androideabi)
    set(clang_target armv7a-linux-androideabi)
    set(cpu --with-arch=armv7-a --with-float=softfp --with-fpu=neon --with-mode=thumb)
elseif(ARCH STREQUAL "aarch64")
    set(target aarch64-linux-android)
    set(clang_target aarch64-linux-android)
    set(cpu --with-arch=armv8-a)
else()
    message(FATAL_ERROR "ARCH must be armv7 or aarch64")
endif()
if(NOT DEFINED JOBS)
    include("${CMAKE_CURRENT_LIST_DIR}/../toolchains/BuildContext.cmake")
    alpha_toolchain_build_jobs(JOBS MAX_JOBS 6 MEMORY_PER_JOB 1536)
elseif(NOT JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "JOBS must be a positive integer")
endif()

get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
cmake_path(ABSOLUTE_PATH NDK NORMALIZE)
cmake_path(ABSOLUTE_PATH OUT NORMALIZE)
foreach(path IN ITEMS "${root}" "${NDK}" "${OUT}")
    if(path MATCHES "[ ;]")
        message(FATAL_ERROR "GNU toolchain build paths must not contain spaces or semicolons: ${path}")
    endif()
endforeach()
set(prefix "${OUT}/install")
set(llvm "${NDK}/toolchains/llvm/prebuilt/linux-x86_64")
foreach(path IN ITEMS "${NDK}/source.properties" "${llvm}/bin/ld.lld" "${llvm}/bin/clang"
                      "${llvm}/sysroot/usr/include/${target}/asm")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Missing Android NDK file or directory: ${path}")
    endif()
endforeach()
file(GLOB platforms RELATIVE "${llvm}/sysroot/usr/lib/${target}" "${llvm}/sysroot/usr/lib/${target}/[0-9]*")
list(FILTER platforms INCLUDE REGEX "^[0-9]+$")
if(NOT platforms)
    message(FATAL_ERROR "Missing Android platforms for ${target} in ${NDK}")
endif()
list(SORT platforms COMPARE NATURAL)
list(GET platforms 0 api)
file(SHA256 "${NDK}/source.properties" ndk_version)
find_program(git_tool git REQUIRED)
find_program(make_tool NAMES gmake make REQUIRED)
find_program(host_gcc gcc REQUIRED)
find_program(host_gxx g++ REQUIRED)
file(READ "${root}/cmake/toolchains/Toolchains.v2.lock.json" lock)
string(JSON manifest GET "${lock}" packages linux-x86_64 linux-x86_64 manifest)
string(JSON version GET "${manifest}" version)
foreach(part IN ITEMS binutils gcc)
    set(${part}_source "${root}/external/submodules/others/${part}")
    set(source "${${part}_source}")
    if(NOT EXISTS "${source}/configure" OR NOT EXISTS "${source}/.git")
        message(FATAL_ERROR "Missing ${part}. Initialize the GNU source submodules first.")
    endif()
    string(JSON ${part}_revision GET "${manifest}" sources "${part}")
    execute_process(COMMAND "${git_tool}" -C "${source}" rev-parse HEAD
        OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${git_tool}" -C "${source}" diff --quiet HEAD -- RESULT_VARIABLE dirty)
    if(NOT revision STREQUAL ${part}_revision OR NOT dirty STREQUAL "0")
        message(FATAL_ERROR "Expected clean ${part} revision ${${part}_revision} in ${source}")
    endif()
endforeach()
file(STRINGS "${gcc_source}/gcc/BASE-VER" source_version LIMIT_COUNT 1)
if(NOT version STREQUAL source_version)
    message(FATAL_ERROR "GCC version mismatch, expected ${version}, found ${source_version}")
endif()

set(common "--target=${target}" "--prefix=${prefix}" "--with-sysroot=${llvm}/sysroot"
    --disable-nls --disable-multilib --disable-shared --disable-werror --without-zstd --with-system-zlib)
set(binutils_options ${common} --disable-gdb --disable-sim --disable-gprofng --disable-gprof --without-debuginfod)
set(as "${prefix}/bin/${target}-as")
# Bionic before API 29 requires compiler-rt emulated thread-local storage.
# Generate the same emutls calls as the NDK for the API 21 runtime.
set(gcc_options ${common} ${cpu} "--with-as=${as}" "--with-ld=${llvm}/bin/ld.lld" --with-gnu-as --with-gnu-ld
    --enable-languages=c,c++ --enable-checking=release --disable-bootstrap --disable-tls --disable-libssp
    --disable-libquadmath --disable-libatomic --disable-libgomp --disable-libsanitizer --disable-libitm
    --disable-libvtv --disable-libstdcxx --disable-libcc1 --disable-analyzer --disable-fixincludes
    --disable-plugin --disable-lto --without-isl --with-gmp=/usr --with-mpc=/usr --with-mpfr=/usr)
# These flags only affect the Linux host executables. The game selects its own optimization level.
set(host_flags "-O1 -g0 -pipe")
execute_process(COMMAND "${host_gxx}" --version OUTPUT_VARIABLE host_version COMMAND_ERROR_IS_FATAL ANY)
string(SHA256 key "${root}|${binutils_revision}|${gcc_revision}|${ndk_version}|${binutils_options}|${gcc_options}|${host_flags}|${host_version}")
file(MAKE_DIRECTORY "${OUT}")
file(LOCK "${OUT}/build.lock" GUARD PROCESS TIMEOUT 7200)
if(EXISTS "${OUT}/configuration")
    file(READ "${OUT}/configuration" prior)
    if(NOT prior STREQUAL key)
        message(FATAL_ERROR "Android toolchain inputs changed. Choose a new OUT directory.")
    endif()
elseif(EXISTS "${prefix}" OR EXISTS "${OUT}/work")
    message(FATAL_ERROR "Refusing to overwrite an unrecognized toolchain in ${OUT}")
else()
    file(WRITE "${OUT}/configuration" "${key}")
endif()
file(MAKE_DIRECTORY "${OUT}/work/gcc" "${OUT}/work/binutils" "${OUT}/logs" "${OUT}/tmp")

# Exclude ignored in-tree downloads of GCC prerequisites. Use the system GMP,
# MPFR, MPC and zlib development packages without changing the shared sources.
set(shadow "${OUT}/work/source")
file(MAKE_DIRECTORY "${shadow}")
execute_process(COMMAND "${git_tool}" -C "${gcc_source}" ls-tree --name-only HEAD
    OUTPUT_VARIABLE children OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" children "${children}")
foreach(entry IN LISTS children)
    if(NOT EXISTS "${shadow}/${entry}")
        file(CREATE_LINK "${gcc_source}/${entry}" "${shadow}/${entry}" SYMBOLIC)
    endif()
endforeach()
set(gcc_source "${shadow}")

function(step part name)
    set(log "${OUT}/logs/${part}-${name}.log")
    message(STATUS "Android ${target} ${part} ${name} (${log})")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=GCC_EXEC_PREFIX --unset=COMPILER_PATH
        --unset=LIBRARY_PATH --unset=CPATH --unset=CPLUS_INCLUDE_PATH --unset=C_INCLUDE_PATH
        --unset=MAKEFLAGS --unset=CPPFLAGS --unset=LDFLAGS --unset=LD_LIBRARY_PATH
        "LC_ALL=C" "TMPDIR=${OUT}/tmp" "CC=${host_gcc}" "CXX=${host_gxx}"
        "CFLAGS=${host_flags}" "CXXFLAGS=${host_flags}" ${ARGN}
        WORKING_DIRECTORY "${OUT}/work/${part}" OUTPUT_FILE "${log}" ERROR_FILE "${log}" RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        file(SIZE "${log}" length)
        math(EXPR start "${length} - 4000")
        if(start LESS 0)
            set(start 0)
        endif()
        file(READ "${log}" tail OFFSET ${start})
        message(FATAL_ERROR "${part} ${name} failed. See ${log}\n${tail}")
    endif()
endfunction()

function(build part goal)
    if(NOT EXISTS "${OUT}/work/${part}/Makefile")
        step("${part}" configure "${${part}_source}/configure" ${${part}_options})
    endif()
    step("${part}" build "${make_tool}" "-j${JOBS}" "all-${goal}" MAKEINFO=true)
    step("${part}" install "${make_tool}" -j1 "install-${goal}" MAKEINFO=true)
    file(TOUCH "${OUT}/work/${part}/installed")
endfunction()
if(NOT EXISTS "${as}" OR NOT EXISTS "${OUT}/work/binutils/installed")
    build(binutils gas)
endif()
set(bin "${prefix}/bin/${target}")
set(frontend "${prefix}/libexec/gcc/${target}/${version}")
if(NOT EXISTS "${bin}-g++" OR NOT EXISTS "${bin}-gcc" OR NOT EXISTS "${frontend}/cc1plus"
   OR NOT EXISTS "${frontend}/cc1" OR NOT EXISTS "${OUT}/work/gcc/installed")
    build(gcc gcc)
endif()
execute_process(COMMAND "${bin}-g++" -dumpfullversion OUTPUT_VARIABLE actual
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT version STREQUAL actual)
    message(FATAL_ERROR "Installed Android compiler reports ${actual}, expected ${version}")
endif()
# Keep the reflection declarations separate from the NDK libc++ search path.
configure_file("${gcc_source}/libstdc++-v3/include/std/meta" "${prefix}/include/alpha-gcc/meta" COPYONLY)

# Also run on reuse. The NDK linker checks the object format and target ABI.
set(probe "${OUT}/work/gcc/alpha-probe")
file(WRITE "${probe}.txt" "A")
file(WRITE "${probe}.cpp" [=[
struct Position { float x, y; };
constexpr auto reflected = ^^Position;
static_assert(reflected == ^^Position);
static_assert(reflected != ^^int);
constexpr unsigned char marker[]{
#embed "alpha-probe.txt"
};
static_assert(sizeof marker == 1 && marker[0] == 'A');
thread_local unsigned ticks;
extern "C" unsigned alphaProbe() { return marker[0] + ticks++; }
]=])
step(gcc probe "${bin}-g++" -std=gnu++26 -freflection -fPIC -fno-exceptions -fno-rtti
    -c "${probe}.cpp" -o "${probe}.o")
step(gcc link "${llvm}/bin/clang" "--target=${clang_target}${api}" -shared -Wl,--no-undefined
    -Wl,-z,max-page-size=16384 "${probe}.o" -o "${probe}.so")
execute_process(COMMAND "${llvm}/bin/llvm-readelf" -lW "${probe}.so"
    OUTPUT_VARIABLE layout COMMAND_ERROR_IS_FATAL ANY)
if(layout MATCHES "\n +TLS +")
    message(FATAL_ERROR "GCC emitted native TLS for Android API ${api}. Rebuild with --disable-tls.")
endif()
message(STATUS "Android GCC ${actual} compiler: ${bin}-g++")
