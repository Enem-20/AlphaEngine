cmake_minimum_required(VERSION 3.20)
project(ufbx LANGUAGES C)

add_library(ufbx STATIC ufbx.c)
target_include_directories(ufbx SYSTEM PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>")
set_target_properties(ufbx PROPERTIES C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE YES)
