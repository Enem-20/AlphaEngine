cmake_minimum_required(VERSION 3.28)
# The release driver also supports older project templates. Keep their
# desktop toolchain setup out of the cross build and leave their files intact.
project(${GAME} LANGUAGES CXX ASM)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine Cartridge NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
if(NOT COMMAND alpha_md_project)
    message(FATAL_ERROR "Update the Mega Drive SDK to build game.megadrive.json")
endif()
enable_testing()
alpha_md_project(${PROJECT_NAME} ROOT "${ROOT}")
