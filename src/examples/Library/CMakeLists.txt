cmake_minimum_required(VERSION 3.28...3.30)
project(AlphaLibraryExample LANGUAGES CXX)

# Neither client imports C++ modules. Avoid scanning a host std module
# when cross-compiling the example with an Android NDK.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)

add_executable(Host main.cpp)
target_link_libraries(Host PRIVATE Alpha::Engine)

option(ALPHA_LIBRARY_SNOWFALL "Build the optional archetype particle example" OFF)
if(ALPHA_LIBRARY_SNOWFALL)
    add_executable(Snowfall snowfall.cpp)
    target_link_libraries(Snowfall PRIVATE Alpha::Engine)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME embedded_engine COMMAND Host)
    if(TARGET Snowfall)
        add_test(NAME snowfall COMMAND Snowfall)
    endif()
    if(WIN32)
        get_property(example_tests DIRECTORY PROPERTY TESTS)
        set_tests_properties(${example_tests} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${AlphaEngine_RUNTIME_DIR}")
    endif()
endif()
