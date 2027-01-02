cmake_minimum_required(VERSION 3.28)
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/Tile test ${suffix}")
set(package "${root}/sdk/lib/cmake/AlphaEngine")
unset(ENV{DESTDIR})

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()
function(reject json why)
    file(WRITE "${root}/project/assets/room.json" "${json}")
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene
        RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err)
    if(rc EQUAL 0 OR NOT "${log}${err}" MATCHES "${why}")
        message(FATAL_ERROR "Expected ${why} but got ${log}${err}")
    endif()
    file(SHA256 "${root}/app/Room.hpp" after)
    if(NOT after STREQUAL valid)
        message(FATAL_ERROR "Failed conversion overwrote the last valid asset")
    endif()
endfunction()

run("${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${root}/sdk")
set(assets "${root}/project/assets")
file(MAKE_DIRECTORY "${assets}")
file(WRITE "${root}/project/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.28)
project(TileTest LANGUAGES CXX ASM)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine Cartridge)
enable_testing()
alpha_md_scene_2d(Room ASSETS assets SCENE assets/room.json)
alpha_md_scene_2d(EmptyFloor ASSETS assets SCENE assets/floor.json)
alpha_add_cartridge(TileTest TITLE "TILE TEST" SOURCES main.cpp)
add_dependencies(TileTest RoomScene EmptyFloorScene)
target_include_directories(TileTest PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
]=])
file(WRITE "${root}/project/main.cpp" [=[
#include <Room.hpp>
#include <EmptyFloor.hpp>
static_assert(Room::scene.actorCount == 1 && Room::actors[0].id == 12);
static_assert(Room::actors[0].x == 160 && Room::actors[0].y == 112);
static_assert(Room::scene.walkable(160,112) && !Room::scene.walkable(-1,0));
static_assert(!Room::scene.walkable(10,12) && Room::scene.walkable(19,12));
static_assert(EmptyFloor::scene.actorCount == 0 && !EmptyFloor::scene.collision);
extern "C" void alphaMain() {
    namespace md = Alpha::Engine::MegaDrive;
    md::initialize();
    Room::scene.upload();
    md::display(true);
    for (;;) md::vblank();
}
]=])
file(COPY_FILE "${PNG}" "${assets}/tile image.png")
file(WRITE "${assets}/wall.mat" [[{"texture":"tile image.png"}]])
file(WRITE "${assets}/room.json" [[{"canvasWidth":320,"canvasHeight":240,"objects":[
    {"id":9,"width":16,"height":16,"x":10,"y":20,"material":"wall.mat","components":[{"type":"Collider2D"}]},
    {"id":12,"width":9,"height":15,"x":160,"y":120,"color":"#88de49","components":[{"type":"Sprite"}]}]}]])
file(WRITE "${assets}/floor.json" [[{"objects":[{"id":1,"x":80,"y":90,"color":"#ee0033"}]}]])
run("${CMAKE_COMMAND}" -S "${root}/project" -B "${root}/app" -G "${GENERATOR}" "-DAlphaEngine_DIR=${package}"
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=${package}/Toolchain.cmake" "-DALPHA_MEGADRIVE_GCC_ROOT=${COMPILER_ROOT}")
run("${CMAKE_COMMAND}" --build "${root}/app" --target TileTestROM)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${root}/app" --no-tests=error --output-on-failure)
file(SHA256 "${root}/app/Room.hpp" initial)
# The same scene can carry replication metadata for a desktop release.
# Nothing from it should reach the exported tables or the cartridge.
file(READ "${assets}/room.json" room)
string(JSON room SET "${room}" objects 0 components 1 [[{"type":"NetworkSession","fields":[{"name":"role","value":1}]}]])
string(JSON room SET "${room}" objects 1 components 1 [[{"type":"NetworkIdentity","fields":[{"name":"fields","value":"Health.hp"}]}]])
string(JSON room SET "${room}" objects 1 components 2 [[{"type":"NetworkTransform","fields":[]}]])
string(JSON room SET "${room}" objects 1 components 3 [[{"type":"NetworkAnimator","fields":[]}]])
string(JSON room SET "${room}" objects 1 components 4 [[{"type":"NetworkPrediction","fields":[]}]])
string(JSON room SET "${room}" objects 2 [[{"id":13,"color":"#00ff00","width":16,"height":16,"x":80,"y":12,"components":[{"type":"NetworkIdentity"},{"type":"NetworkPrefab"}]}]])
string(JSON room SET "${room}" objects 3 [[{"id":15,"parent":14,"material":"must-not-be-loaded.mat"}]])
string(JSON room SET "${room}" objects 4 [[{"id":14,"parent":13,"width":10,"height":24,"color":"#ffcc00"}]])
file(WRITE "${assets}/room.json" "${room}")
run("${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene)
file(SHA256 "${root}/app/Room.hpp" shared)
if(NOT shared STREQUAL initial)
    message(FATAL_ERROR "Network metadata changed the Mega Drive scene")
endif()
file(WRITE "${assets}/wall.mat" [[{"r":0,"g":0,"b":0.5,"texture":"tile image.png"}]])
run("${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene)
file(SHA256 "${root}/app/Room.hpp" valid)
if(initial STREQUAL valid)
    message(FATAL_ERROR "Material edits failed to invalidate the exported tile map")
endif()
reject([[{"objects":[{"id":1},{"id":1}]}]] "duplicate")
reject([[{"objects":[{"id":2,"role":"Model"}]}]] "axis-aligned")
reject([[{"objects":[{"id":3,"material":"../main.cpp"}]}]] "outside root")
reject([[{"objects":[{"id":4,"width":32,"components":[{"type":"Sprite"}]}]}]] "16x32")
file(REMOVE_RECURSE "${root}")
