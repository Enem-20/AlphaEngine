alpha_add_game(test_game_api DEVICE_ENTRY)
add_subdirectory(network)
if(ALPHA_FLAG_REFLECTION OR ALPHA_NATIVE_REFLECTION)
    set(demo "${PROJECT_SOURCE_DIR}/src/examples/AlphaDemo")
    alpha_add_game(test_portable_demo OWN_MAIN MAIN "${demo}/main.cpp" ASSETS "${demo}/assets" LIMITS "${demo}/limits.json")
    add_dependencies(test_game_api test_portable_demo)
    add_test(NAME portable_demo COMMAND test_portable_demo --headless --frames 3)
    add_test(NAME portable_model COMMAND test_portable_demo --headless --3d --frames 3)
    add_test(NAME portable_save COMMAND test_portable_demo --headless --frames 3 --save "${CMAKE_CURRENT_BINARY_DIR}/demo.asav")
    add_test(NAME portable_restore COMMAND test_portable_demo --headless --frames 3 --load "${CMAKE_CURRENT_BINARY_DIR}/demo.asav")
    set_tests_properties(portable_save PROPERTIES FIXTURES_SETUP portable_scene)
    set_tests_properties(portable_restore PROPERTIES FIXTURES_REQUIRED portable_scene)
    set_tests_properties(portable_demo portable_model portable_save portable_restore PROPERTIES FAIL_REGULAR_EXPRESSION "AlphaDemo:")
endif()

alpha_add_game(test_scene_runtime OWN_MAIN MAIN runtime.cpp LUA scene_lua
    SCRIPTS "${PROJECT_SOURCE_DIR}/src/examples/AlphaDemo/scripts/cpp"
    ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
add_test(NAME scene_runtime COMMAND test_scene_runtime)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scene-save")
set_tests_properties(scene_runtime PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scene-save")

if(TARGET AlphaPortableLua AND (NOT DEFINED ALPHA_GAME_LUA OR ALPHA_GAME_LUA))
    alpha_add_game(test_fixed_restore MAIN fixed_restore.cpp LUA scene_lua
        LIMITS "${CMAKE_CURRENT_SOURCE_DIR}/fixed_restore.json"
        ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
    add_test(NAME fixed_restore_recovery COMMAND test_fixed_restore --headless --silent)
    alpha_add_game(test_packed_save_extension OWN_MAIN MAIN ../save_extension.cpp LUA scene_lua
        LIMITS "${CMAKE_CURRENT_SOURCE_DIR}/fixed_restore.json"
        ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
    target_compile_definitions(test_packed_save_extension PRIVATE ALPHA_TEST_EXTENSION_ROLLBACK=1)
    add_test(NAME packed_save_extension COMMAND test_packed_save_extension)
    alpha_add_game(test_packed_world_journal OWN_MAIN MAIN ../world_journal.cpp
        ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
    add_test(NAME packed_world_journal COMMAND test_packed_world_journal)
    if(ALPHA_FLAG_REFLECTION OR ALPHA_NATIVE_REFLECTION)
        alpha_add_game(test_world_levels OWN_MAIN MAIN world_levels.cpp
            LIMITS "${CMAKE_CURRENT_SOURCE_DIR}/world_levels/limits.json"
            ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
        set(world_template "${PROJECT_SOURCE_DIR}/cmake/project/levels/cmake")
        file(GLOB world_defaults CONFIGURE_DEPENDS "${world_template}/defaults/*.cpp")
        target_sources(test_world_levels PRIVATE "${world_template}/SceneConstruction.cpp"
            "${world_template}/ComponentRegistry.cpp" ${world_defaults})
        target_include_directories(test_world_levels PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/world_levels" "${world_template}")
        target_compile_definitions(test_world_levels PRIVATE ALPHA_SCENE_SCREENS=1 ALPHA_GAME_SCENES=1)
        add_test(NAME world_levels COMMAND test_world_levels)
        alpha_add_game(test_scene_effects OWN_MAIN MAIN physics_effects/main.cpp
            ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
        target_sources(test_scene_effects PRIVATE "${world_template}/SceneConstruction.cpp"
            "${world_template}/ComponentRegistry.cpp" ${world_defaults})
        target_include_directories(test_scene_effects PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/physics_effects" "${world_template}")
        target_compile_definitions(test_scene_effects PRIVATE ALPHA_GAME_SCENES=1 ALPHA_PHYSICS_3D=1
            ALPHA_PORTABLE_3D=1 ALPHA_SCENE_ADVANCED_PHYSICS=1 ALPHA_SCENE_VEHICLES=1
            ALPHA_SCENE_RAGDOLLS=1 ALPHA_SCENE_FRACTURES=1)
        add_test(NAME scene_effects COMMAND test_scene_effects)
        alpha_add_game(test_scene_npc OWN_MAIN MAIN npc/main.cpp
            ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
        include("${PROJECT_SOURCE_DIR}/cmake/project/starter/SceneSystems.cmake")
        set(npc_registry "${CMAKE_CURRENT_BINARY_DIR}/npc-registry")
        alpha_scene_systems("${CMAKE_CURRENT_SOURCE_DIR}/npc" "${npc_registry}" OFF npc_count npc_sources)
        target_sources(test_scene_npc PRIVATE "${world_template}/SceneConstruction.cpp"
            "${world_template}/ComponentRegistry.cpp" ${world_defaults})
        target_include_directories(test_scene_npc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/npc" "${world_template}" "${npc_registry}")
        target_compile_definitions(test_scene_npc PRIVATE ALPHA_GAME_SCENES=1 ALPHA_PHYSICS_3D=1
            ALPHA_PORTABLE_3D=1 ALPHA_SCENE_NPCS=1 ALPHA_SCENE_CHARACTER_MOTOR=1 ALPHA_SCENE_MOTION_LINK=1
            ALPHA_SCENE_DYNAMIC_NAVIGATION=1 ALPHA_SCENE_ADAPTIVE_UPDATE=1)
        add_test(NAME scene_npc COMMAND test_scene_npc)
        alpha_add_game(test_simulation CUSTOM_ENTRY MAIN ../simulation.cpp SCRIPTS OFF LUA OFF
            ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
        target_compile_definitions(test_simulation PRIVATE ALPHA_SCENE_FIXED_HZ=60 ALPHA_SCENE_INTERPOLATION=1)
        add_test(NAME simulation COMMAND test_simulation)
        alpha_add_game(test_packed_simulation OWN_MAIN MAIN ../simulation.cpp
            ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
        target_compile_definitions(test_packed_simulation PRIVATE ALPHA_SCENE_FIXED_HZ=60 ALPHA_SCENE_INTERPOLATION=1)
        add_test(NAME packed_simulation COMMAND test_packed_simulation)
    endif()
    alpha_add_game(test_packed_world_scripts OWN_MAIN MAIN ../world_scripts.cpp LUA scene_lua
        LIMITS "${CMAKE_CURRENT_SOURCE_DIR}/fixed_restore.json"
        ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
    add_test(NAME packed_world_scripts COMMAND test_packed_world_scripts)
    alpha_add_game(test_packed_legacy_migration OWN_MAIN MAIN ../legacy_migration.cpp
        ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
    add_test(NAME packed_legacy_migration COMMAND test_packed_legacy_migration)
endif()

alpha_add_game(test_scene_materials OWN_MAIN MAIN ../scene_materials.cpp
    ASSETS "${PROJECT_SOURCE_DIR}/tests/scene_materials")
add_test(NAME scene_materials COMMAND test_scene_materials)

alpha_add_game(test_game_contract MAIN contract.cpp
    ASSETS "${PROJECT_SOURCE_DIR}/cmake/project/portable/game/assets")
add_test(NAME game_contract COMMAND test_game_contract --backend gl33 --headless --silent)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contract")
set_tests_properties(game_contract PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contract" TIMEOUT 20)

block()
    set(levels "${PROJECT_SOURCE_DIR}/cmake/project/levels")
    set(live "${CMAKE_CURRENT_BINARY_DIR}/live")
    file(MAKE_DIRECTORY "${live}")
    alpha_add_game(test_game_development OWN_MAIN MAIN development.cpp LUA scene_lua ASSETS "${levels}/assets")
    file(GLOB defaults CONFIGURE_DEPENDS "${levels}/cmake/defaults/*.cpp")
    target_sources(test_game_development PRIVATE "${levels}/cmake/SceneConstruction.cpp"
        "${levels}/cmake/ComponentRegistry.cpp" ${defaults})
    include("${PROJECT_SOURCE_DIR}/cmake/CompileCanvas.cmake")
    function(test_canvas name file)
        set(output "${CMAKE_CURRENT_BINARY_DIR}/${name}.hpp")
        add_custom_command(OUTPUT "${output}"
            COMMAND "${CMAKE_COMMAND}" "-DALPHA_WIDGET_SCHEMA=${ALPHA_WIDGET_SCHEMA}"
                "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/${file}" "-DOUTPUT=${output}" "-DNAME=${name}"
                -P "${PROJECT_SOURCE_DIR}/cmake/CompileCanvas.cmake"
            DEPENDS "${file}" "${ALPHA_WIDGET_SCHEMA}" "${PROJECT_SOURCE_DIR}/cmake/CompileCanvas.cmake"
                "${PROJECT_SOURCE_DIR}/cmake/Canvas.hpp.in" "${PROJECT_SOURCE_DIR}/cmake/CanvasSyntax.cmake" "${PROJECT_SOURCE_DIR}/cmake/Canvas.lua" VERBATIM)
        target_sources(test_game_development PRIVATE "${output}")
    endfunction()
    test_canvas(TestCanvas canvas.json)
    find_program(test_canvas_lua NAMES lua luajit)
    if(test_canvas_lua)
        add_test(NAME canvas_conversion COMMAND "${CMAKE_COMMAND}" "-DALPHA_WIDGET_SCHEMA=${ALPHA_WIDGET_SCHEMA}" "-DALPHA_CANVAS_TOOL=$<TARGET_FILE:AlphaTool>" "-Ddir=${CMAKE_CURRENT_BINARY_DIR}/conversion" -P "${CMAKE_CURRENT_SOURCE_DIR}/CanvasConversion.cmake")
        test_canvas(TestColumn column.lua)
        target_compile_definitions(test_game_development PRIVATE TEST_COLUMN_EXPORT=1)
    endif()
    target_include_directories(test_game_development PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(test_game_development PRIVATE ALPHA_LIVE_LUA_DIR="${live}")
    set(PROJECT_NAME test_game_development)
    set(ALPHA_SCENE_FILE "${levels}/assets/scenes.json")
    include("${levels}/cmake/Scenes.cmake")
    add_test(NAME game_development COMMAND test_game_development)
endblock()
