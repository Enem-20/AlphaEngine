include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/AlphaAndroid.cmake")

# Use the console layout and fixed resource pools, compiled for the Android ABI.
# Prepared contains generated C++ and the data archive. The NDK compiles all objects for ARM.
function(alpha_android_fixed_game target game prepared)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(platform "${root}/fixed")
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(code "${prepared}/scene-code")
    set(source "${game}/src")
    if(NOT EXISTS "${code}/ComponentIncludes.hpp" OR NOT EXISTS "${prepared}/scenes/Levels.cpp")
        message(FATAL_ERROR "Missing fixed scene build in ${prepared}")
    endif()
    file(MAKE_DIRECTORY "${generated}")
    file(GLOB components CONFIGURE_DEPENDS "${source}/components/*.cpp" "${source}/components/*.hpp")
    add_library(${target} STATIC ${components}
        "${source}/game.config.cpp" "${prepared}/scenes/Levels.cpp"
        "${root}/../project/levels/cmake/ComponentRegistry.cpp"
        "${root}/../project/levels/cmake/SceneConstruction.cpp"
        "${platform}/GameWindows.cpp" "${platform}/Shared.cpp" "${platform}/Settings.cpp"
        "${platform}/FixedDevice.cpp" "${platform}/FixedAssets.cpp" "${platform}/FixedSlots.cpp")
    target_compile_features(${target} PUBLIC cxx_std_23)
    target_compile_options(${target} PUBLIC -fno-exceptions -fno-rtti -fsigned-char -ffunction-sections -fdata-sections)
    target_compile_definitions(${target} PUBLIC ALPHA_EMBEDDED=1 ALPHA_STATIC_ENGINE=1 ALPHA_PACKED_GAME=1
        ALPHA_PS1=1 ALPHA_FIXED_SOFTWARE=1 ALPHA_REQUIRE_STATIC_REFLECTION=1 ALPHA_GAME_SCENES=1
        ALPHA_NO_SCENE_LUA=1 ALPHA_PHYSICS_2D=1 ALPHA_PHYSICS_FIXED=1 ALPHA_PORTABLE_2D=1)
    target_include_directories(${target} PUBLIC "${generated}" "${prepared}/game-data/${PROJECT_NAME}"
        "${root}/../project/levels/cmake" "${root}/../project" "${code}" "${code}/import"
        "${source}" "${prepared}/scenes" "${platform}" "${root}/../../../../include")
    set_target_properties(${target} PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 32
        POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
endfunction()
