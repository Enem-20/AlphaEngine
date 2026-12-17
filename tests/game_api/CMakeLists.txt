alpha_add_game(test_game_api DEVICE_ENTRY)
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
    ASSETS "${PROJECT_SOURCE_DIR}/src/cmake/project/portable/game/assets")
add_test(NAME scene_runtime COMMAND test_scene_runtime)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scene-save")
set_tests_properties(scene_runtime PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scene-save")

alpha_add_game(test_scene_materials OWN_MAIN MAIN ../scene_materials.cpp
    ASSETS "${PROJECT_SOURCE_DIR}/tests/scene_materials")
add_test(NAME scene_materials COMMAND test_scene_materials)

alpha_add_game(test_game_contract MAIN contract.cpp
    ASSETS "${PROJECT_SOURCE_DIR}/src/cmake/project/portable/game/assets")
add_test(NAME game_contract COMMAND test_game_contract --headless --silent)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contract")
set_tests_properties(game_contract PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contract" TIMEOUT 20)
