cmake_minimum_required(VERSION 3.28)
# Reusing a modern distribution's libstdc++.a can pull in symbols newer
# than the target glibc. Build the archive against the same headers as the SDK.
set(prefix "${WORK}/install")
if(EXISTS "${WORK}/ready")
    return()
endif()
set(build "${WORK}/build")
file(MAKE_DIRECTORY "${build}/threads")
file(COPY_FILE "${GCC}/libgcc/gthr-posix.h" "${build}/threads/gthr-default.h")
set(lib "${SYSROOT}/usr/lib/x86_64-linux-gnu")
set(flags "--sysroot=${SYSROOT} -isystem ${SYSROOT}/usr/include/x86_64-linux-gnu")
set(headers "include/c++/${VERSION}")
if(NOT EXISTS "${build}/Makefile")
    # During configure the new archive doesn't exist yet. Link probe programs
    # against the target sysroot's ABI stub. Pulling in the build machine's
    # newer libstdc++.so makes working POSIX functions look unavailable.
    file(MAKE_DIRECTORY "${build}/bootstrap")
    file(CREATE_LINK "${lib}/libstdc++.so.6" "${build}/bootstrap/libstdc++.so" SYMBOLIC)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "CC=${NATIVE}/bin/gcc" "CXX=${NATIVE}/bin/g++"
        "CPPFLAGS=-I${build}/threads ${flags}" "CFLAGS=-O2 -g0 -fPIC" "CXXFLAGS=-O2 -g0 -fPIC"
        "LDFLAGS=--sysroot=${SYSROOT} -B${lib}/ -L${build}/bootstrap -L${lib}"
        bash "${GCC}/libstdc++-v3/configure" "--prefix=${prefix}" "--with-gxx-include-dir=${prefix}/${headers}"
        --disable-multilib --enable-static --disable-shared --with-pic --disable-libstdcxx-pch --disable-nls
        WORKING_DIRECTORY "${build}" COMMAND_ERROR_IS_FATAL ANY)
endif()
foreach(step IN ITEMS all install)
    execute_process(COMMAND make "-j${JOBS}" "${step}" WORKING_DIRECTORY "${build}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
if(EXISTS "${prefix}/lib64/libstdc++.a")
    file(COPY "${prefix}/lib64/libstdc++.a" "${prefix}/lib64/libsupc++.a" DESTINATION "${prefix}/lib")
endif()
file(WRITE "${build}/probe.cpp" [=[
#include <format>
#include <filesystem>
#include <thread>
#include <iostream>
int main(int, char** argv) {
    std::error_code ec;
    auto link = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec || std::filesystem::canonical(argv[0], ec) != link || ec) return 1;
    std::jthread t([] {std::cout << std::format("{}", 42);});
}
]=])
set(probe "${NATIVE}/bin/g++" -std=c++26 "--sysroot=${SYSROOT}"
    -nostdinc++ -isystem "${prefix}/${headers}" -isystem "${SYSROOT}/usr/include/x86_64-linux-gnu"
    "-B${lib}/" "-L${prefix}/lib" "-L${lib}" -static-libgcc -static-libstdc++ -pthread
    "${build}/probe.cpp")
# The engine's shared modules also link this static runtime.
execute_process(COMMAND ${probe} -fPIC -shared -Wl,-z,defs -o "${build}/probe.so" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${probe} -o "${build}/probe" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${build}/probe" OUTPUT_VARIABLE answer COMMAND_ERROR_IS_FATAL ANY)
if(NOT answer STREQUAL "42")
    message(FATAL_ERROR "Linux runtime probe failed")
endif()
file(COPY "${prefix}/${headers}" DESTINATION "${SYSROOT}/usr/include/c++")
file(COPY "${prefix}/lib/libstdc++.a" "${prefix}/lib/libsupc++.a" DESTINATION "${lib}")
file(TOUCH "${WORK}/ready")
