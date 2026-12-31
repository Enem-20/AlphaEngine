cmake_minimum_required(VERSION 3.28)
project(StarRun LANGUAGES CXX)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)
include("${AlphaEngine_DIR}/android/AlphaAndroid.cmake")

add_library(StarRun SHARED NativeActivity.cpp)
target_link_libraries(StarRun PRIVATE Alpha::Engine android log)
set(ALPHA_ANDROID_OTHER_LIBRARY "" CACHE FILEPATH "Optional libStarRun.so from the other ARM build")
alpha_android_apk(TARGET StarRun PACKAGE org.alphaengine.starrun TITLE "Star Run"
    RESOURCES res ICON "@drawable/star_run"
    OTHER_LIBRARY "${ALPHA_ANDROID_OTHER_LIBRARY}")

if(CMAKE_CROSSCOMPILING_EMULATOR MATCHES "(^|/)qemu-(aarch64|arm)(-static)?(;|$)")
    enable_testing()
    add_executable(StarRunTest Test.cpp)
    target_link_libraries(StarRunTest PRIVATE Alpha::Engine)
    target_link_options(StarRunTest PRIVATE -static -no-pie)
    add_test(NAME star_run COMMAND StarRunTest)
    set_tests_properties(star_run PROPERTIES TIMEOUT 30)
endif()
