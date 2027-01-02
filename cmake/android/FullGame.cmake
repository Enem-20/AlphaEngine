include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/AlphaAndroid.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Lua.cmake")

# Compile the full packed runtime against a prepared, platform-independent
# game archive. Keep the host implementation outside ALPHA_PACKED_GAME.
function(alpha_android_full_game target game prepared)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(platform "${root}/full")
    set(code "${prepared}/scene-code")
    set(source "${game}/src")
    set(data "${prepared}/game-data/${PROJECT_NAME}")
    if(NOT TARGET Alpha::Engine OR NOT EXISTS "${code}/ComponentIncludes.hpp" OR
        NOT EXISTS "${prepared}/scenes/Levels.cpp" OR NOT EXISTS "${data}/Alpha/Engine/GameMaterials.hpp")
        message(FATAL_ERROR "Expected an Android Engine SDK and a prepared packed game in ${prepared}")
    endif()
    add_library(${target}Host STATIC "${platform}/Device.cpp" "${platform}/GameWindows.cpp"
        "${platform}/Audio.cpp" "${platform}/FixedSlots.cpp")
    target_link_libraries(${target}Host PUBLIC Alpha::Engine)
    target_include_directories(${target}Host PUBLIC "${data}" "${platform}")
    target_compile_options(${target}Host PUBLIC -fno-exceptions -frtti -fsigned-char -ffunction-sections -fdata-sections)
    target_compile_features(${target}Host PUBLIC cxx_std_23)
    file(GLOB components CONFIGURE_DEPENDS "${source}/components/*.cpp")
    add_library(${target} STATIC ${components} "${source}/game.config.cpp" "${prepared}/scenes/Levels.cpp"
        "${root}/../project/levels/cmake/ComponentRegistry.cpp"
        "${root}/../project/levels/cmake/SceneConstruction.cpp"
        "${platform}/Canvas.cpp" "${platform}/Archive.cpp")
    target_link_libraries(${target} PUBLIC ${target}Host Alpha::Json)
    file(GLOB network_flag CONFIGURE_DEPENDS "${prepared}/scenes/Network.enabled")
    if(network_flag)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${network_flag}")
        file(READ "${network_flag}" scene_network)
        if(scene_network)
            target_compile_definitions(${target} PUBLIC ALPHA_SCENE_NETWORK=1)
        endif()
    endif()
    file(GLOB split_flag CONFIGURE_DEPENDS "${prepared}/scenes/SplitScreen.enabled")
    if(split_flag)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${split_flag}")
        file(READ "${split_flag}" scene_split_screen)
        if(scene_split_screen)
            target_compile_definitions(${target} PUBLIC ALPHA_SCENE_SPLIT_SCREEN=1)
        endif()
    endif()
    alpha_android_lua(${target})
    target_compile_definitions(${target} PUBLIC ALPHA_PACKED_GAME=1 ALPHA_REQUIRE_STATIC_REFLECTION=1
        ALPHA_CUSTOM_GAME_CONFIG=1 ALPHA_GAME_SCENES=1 ALPHA_GAME_WATCH_MODULES=0
        ALPHA_GAME_PACK="${PROJECT_NAME}.pak" ALPHA_PHYSICS_2D=1 ALPHA_PHYSICS_3D=1
        ALPHA_PORTABLE_2D=1 ALPHA_PORTABLE_3D=1)
    target_include_directories(${target} PUBLIC "${root}/../project/levels/cmake"
        "${code}/import" "${root}/../project" "${code}" "${source}" "${prepared}/dialogue" "${prepared}/scenes")
    set_target_properties(${target} ${target}Host PROPERTIES POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
    set_target_properties(${target} PROPERTIES ALPHA_GAME_PACKED TRUE UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 16)
endfunction()
