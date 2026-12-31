cmake_minimum_required(VERSION 3.28)
# Exercise the installed target and linker files from an unrelated project.
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/Mega Drive ${suffix}")
set(sdk "${root}/sdk")
set(package "${sdk}/lib/cmake/AlphaEngine")
unset(ENV{DESTDIR})

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${sdk}")
set(options -G "${GENERATOR}" "-DAlphaEngine_DIR=${package}" "-DCMAKE_BUILD_TYPE=${CONFIG}"
    "-DCMAKE_TOOLCHAIN_FILE=${package}/Toolchain.cmake" "-DALPHA_MEGADRIVE_GCC_ROOT=${COMPILER_ROOT}")
file(MAKE_DIRECTORY "${root}/application")
file(WRITE "${root}/application/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.28)
project(Host LANGUAGES CXX)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)
if(COMMAND alpha_add_cartridge OR TARGET Alpha::Tool)
    message(FATAL_ERROR "Engine-only consumer loaded cartridge tools")
endif()
add_executable(Host host.cpp)
target_link_libraries(Host PRIVATE Alpha::Engine gcc)
target_link_options(Host PRIVATE -nostdlib -static -Wl,-e,_start,--gc-sections)
]=])
file(WRITE "${root}/application/host.cpp" [=[
#include <Alpha/Engine/Engine.hpp>
#if !ALPHA_MEGADRIVE || !defined(__mc68000__) || __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
#error Wrong compiler or missing definitions
#endif
using namespace Alpha::Engine;
Status update(Runtime& game) {
    MegaDrive::ScenePhysics<2, 4> physics;
    if (auto s = physics.step(game); !s) return s;
    return game.tick(1.f / 60);
}
int play() {
    auto game = Runtime::create({.frameLimit = 1, .headless = true});
    if (!game) return 1;
    auto actor = game->createObject("Runner");
    if (!actor) return 2;
    auto* body = (*actor)->addComponent<MegaDrive::Body2D>();
    if (!body) return 3;
    body->velocity[0] = MegaDrive::Fixed(8);
    if (!update(*game) || !game->shouldQuit()) return 4;
    return body->position[0].integer() == 8 ? 0 : 5;
}
extern "C" void _start() {
    register int result asm("d1") = play();
    register int syscall asm("d0") = 1;
    asm volatile("trap #0" :: "d"(result), "d"(syscall) : "memory");
    __builtin_unreachable();
}
]=])
run("${CMAKE_COMMAND}" -S "${root}/application" -B "${root}/lib-build" ${options})
run("${CMAKE_COMMAND}" --build "${root}/lib-build")
if(QEMU)
    run("${QEMU}" -cpu m68000 "${root}/lib-build/Host")
endif()
run("${CMAKE_COMMAND}" -S "${sdk}/examples/Orbit" -B "${root}/game" ${options})
run("${CMAKE_COMMAND}" --build "${root}/game")
run("${CMAKE_CTEST_COMMAND}" --test-dir "${root}/game" --output-on-failure --no-tests=error)
run("${CMAKE_COMMAND}" -E compare_files "${root}/game/bin/Orbit.bin" "${BUILD}/bin/Orbit.bin")
file(REMOVE_RECURSE "${root}")
