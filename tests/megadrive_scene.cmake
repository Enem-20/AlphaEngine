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
alpha_md_scene_2d(Crowd ASSETS assets SCENE assets/crowd.json)
alpha_add_cartridge(TileTest TITLE "TILE TEST" SOURCES main.cpp)
add_dependencies(TileTest RoomScene EmptyFloorScene CrowdScene)
target_include_directories(TileTest PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
]=])
file(WRITE "${root}/project/main.cpp" [=[
#include <Room.hpp>
#include <EmptyFloor.hpp>
#include <Crowd.hpp>
static_assert(Room::scene.actorCount == 1 && Room::actors[0].id == 12);
static_assert(Room::actor<12>() == &Room::actors[0] && Room::actor(12) == Room::actor<12>());
static_assert(!Room::actor<9>() && !Room::actor(0) && !Room::actor(13));
static_assert(Room::MD::TileActors<Room::actors>::index.bytes == 0);
static_assert(Room::actors[0].x == 160 && Room::actors[0].y == 112);
static_assert(Room::scene.walkable(160,112) && !Room::scene.walkable(-1,0));
static_assert(!Room::scene.walkable(10,12) && Room::scene.walkable(19,12));
static_assert(EmptyFloor::scene.actorCount == 0 && !EmptyFloor::scene.collision);
static_assert(!EmptyFloor::actor<1>() && !EmptyFloor::actor(1));
static_assert(Crowd::scene.actorCount == 32 && Crowd::actor<0xffffffffu>() == &Crowd::actors[31]);
static_assert(Crowd::actor(0xffffffffu) == Crowd::actor<0xffffffffu>() && !Crowd::actor(42));
static_assert(Crowd::MD::TileActors<Crowd::actors>::index.bytes > 0);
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
set(crowd "")
set(separator "")
foreach(i RANGE 1 32)
    math(EXPR id "0xffffffff - (32 - ${i}) * 65539")
    string(APPEND crowd "${separator}{\"id\":${id},\"x\":160,\"y\":120,\"width\":8,\"height\":16,\"components\":[{\"type\":\"Sprite\"}]}")
    set(separator ",")
endforeach()
file(WRITE "${assets}/crowd.json" "{\"objects\":[${crowd}]}")
run("${CMAKE_COMMAND}" -S "${root}/project" -B "${root}/app" -G "${GENERATOR}" "-DAlphaEngine_DIR=${package}"
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=${package}/Toolchain.cmake" "-DALPHA_MEGADRIVE_GCC_ROOT=${COMPILER_ROOT}")
run("${CMAKE_COMMAND}" --build "${root}/app" --target TileTestROM)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${root}/app" --no-tests=error --output-on-failure)
file(SHA256 "${root}/app/Room.hpp" initial)
file(MAKE_DIRECTORY "${root}/project/retro")
set(override "${root}/project/retro/Room.mdedit")
file(COPY_FILE "${root}/app/Room.mdtiles" "${override}")
run("${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene)
file(SHA256 "${root}/app/Room.hpp" unchanged)
if(NOT initial STREQUAL unchanged)
    message(FATAL_ERROR "Unmodified pattern override changed the generated scene")
endif()
file(WRITE "${override}" "MDT1")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene
    RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err)
file(SHA256 "${root}/app/Room.hpp" preserved)
if(rc EQUAL 0 OR NOT "${log}${err}" MATCHES "Invalid pattern file" OR NOT initial STREQUAL preserved)
    message(FATAL_ERROR "Invalid tile edit was not rejected atomically")
endif()
file(RENAME "${override}" "${root}/project/retro/bad.mdedit")
run("${CMAKE_COMMAND}" --build "${root}/app" --target RoomScene)
file(READ "${root}/app/Room.mdvideo" video)
file(READ "${root}/app/Room.hpp" room_header)
if(NOT video MATCHES "^MDVIDEO1 ([0-9]+) 1536 48 ")
    message(FATAL_ERROR "Missing Mega Drive video report or wrong palette count")
endif()
set(patterns "${CMAKE_MATCH_1}")
if(NOT room_header MATCHES "actors,48,${patterns},1,")
    message(FATAL_ERROR "Video report and scene tile counts disagree")
endif()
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
