cmake_minimum_required(VERSION 3.28)
# Exercise the normal generated project and installed SDK. No custom cartridge
# entry point, manually added game sources or host versions of the game types.
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/Shared cartridge ${suffix}")
set(package "${root}/sdk/lib/cmake/AlphaEngine")
set(project "${root}/game")
set(app "${project}/build/megadrive")
unset(ENV{DESTDIR})

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${root}/sdk")
set(GAME_NAME Runner)
set(GAME_BUILD [[message(FATAL_ERROR "The console must not initialize desktop modules")]])
configure_file("${CMAKE_CURRENT_LIST_DIR}/../cmake/project/portable/CMakeLists.txt.in"
    "${project}/CMakeLists.txt" @ONLY)
set(manifest [=[{
    "scene": "assets/scenes/Track.json", "capacity": 2,
    "components": ["Motion"], "systems": ["MoveSystem"]
}]=])
file(WRITE "${project}/game.megadrive.json" "${manifest}")
file(WRITE "${project}/assets/scenes/Track.json" [=[{"objects":[
    {"id":19,"name":"Lead","components":[
        {"type":"Transform2D","fields":[{"name":"x","value":40},{"name":"y","value":80}]},
        {"type":"Rectangle","fields":[{"name":"width","value":8},{"name":"height","value":16}]},
        {"type":"Sprite"},{"type":"Motion","fields":[{"name":"speed","value":7}]}]},
    {"id":72,"name":"Chase","x":10,"y":110,"width":8,"height":16,
     "components":[{"type":"Sprite"},{"type":"Motion","fields":[]}]}
]}]=])
file(WRITE "${project}/src/components/Motion.hpp" [=[
#pragma once
namespace Gameplay::Components {
struct Motion {
    int speed{3};
    bool enabled{true};
};
}
]=])
file(WRITE "${project}/src/systems/MoveSystem.hpp" [=[
#pragma once
#include "components/Motion.hpp"
#include <Alpha/Contracts/Transform.hpp>
namespace Gameplay {
struct MoveSystem {
    static constexpr void startEach(Components::Motion& motion) {
        if (motion.enabled) ++motion.speed;
    }
    static void updateEach(float dt, Alpha::Engine::Transform& pose, const Components::Motion& motion);
};
}
]=])
file(WRITE "${project}/src/systems/MoveSystem.cpp" [=[
#include "MoveSystem.hpp"
#include <GameScene.hpp>
namespace Gameplay {
static_assert(GameScene::initial.count == 2);
static_assert(GameScene::initial.object<19>().get<Components::Motion>().speed == 8);
static_assert(GameScene::initial.object<72>().get<Components::Motion>().speed == 4);
void MoveSystem::updateEach(float dt, Alpha::Engine::Transform& pose, const Components::Motion& motion) {
    pose.position.x += dt * motion.speed;
}
}
]=])

run("${CMAKE_COMMAND}" -S "${project}" -B "${app}" -G "${GENERATOR}" "-DAlphaEngine_DIR=${package}"
    -DALPHA_GAME_PROFILE=megadrive -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=${package}/Toolchain.cmake"
    "-DALPHA_MEGADRIVE_GCC_ROOT=${COMPILER_ROOT}")
run("${CMAKE_COMMAND}" --build "${app}" --target RunnerROM)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${app}" --no-tests=error --output-on-failure)

# Changing only the manifest must trigger the converter. A failed conversion
# must leave the previous working cartridge intact.
file(SHA256 "${app}/bin/Runner.bin" valid)
string(JSON smaller SET "${manifest}" capacity 1)
file(WRITE "${project}/game.megadrive.json" "${smaller}")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${app}" --target RunnerROM
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(SHA256 "${app}/bin/Runner.bin" after)
if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "capacity exceeded on Chase" OR NOT after STREQUAL valid)
    message(FATAL_ERROR "Expected rejection of the second actor without replacing the ROM. ${out}${err}")
endif()
string(JSON incomplete SET "${manifest}" components "[]")
file(WRITE "${project}/game.megadrive.json" "${incomplete}")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${app}" --target RunnerROM
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(SHA256 "${app}/bin/Runner.bin" after)
if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "Select all startEach components" OR NOT after STREQUAL valid)
    message(FATAL_ERROR "Expected rejection of a missing component without replacing the ROM. ${out}${err}")
endif()
file(REMOVE_RECURSE "${root}")
