include("${CMAKE_CURRENT_LIST_DIR}/../../PlayStation.cmake")
project(AlphaEngine VERSION 0.35.0 LANGUAGES C CXX ASM)
include("${CMAKE_CURRENT_LIST_DIR}/../../GNUStandard.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/../../Optimization.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../PlayStationOptimization.cmake")

alpha_ps1_release_sdk_optimization()
alpha_initialize_optimization()

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${PROJECT_BINARY_DIR}/install" CACHE PATH "SDK install directory" FORCE)
endif()
include(CTest)
add_subdirectory(src/contracts)
add_subdirectory(src/engine/platform/ps1)
option(ALPHA_BUILD_EXAMPLE "Build the sample application" ON)
if(ALPHA_BUILD_EXAMPLE)
    set(ALPHA_PS1_GAME "${PROJECT_SOURCE_DIR}/cmake/project/portable/game" CACHE PATH "PlayStation game source directory")
    add_subdirectory("${ALPHA_PS1_GAME}" bin)
endif()


foreach(target IN ITEMS
    AlphaEngine
    AlphaRenderer
    AlphaAudio
    AlphaPortableLua
    AlphaReflectionTest
)
    if(TARGET "${target}")
        alpha_apply_optimization("${target}")
    endif()
endforeach()
