foreach(version IN ITEMS 1 2)
    set(target PaletteLoader${version})
    alpha_asset_module(${target} Palette.cpp NAME PaletteLoader)
    target_compile_definitions(${target} PRIVATE PALETTE_VERSION=${version})
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixtures"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
endforeach()

alpha_test(asset_api $<TARGET_FILE:AlphaResources> $<TARGET_FILE:AlphaLua>
    $<TARGET_FILE:PaletteLoader1> $<TARGET_FILE:PaletteLoader2>)
target_link_libraries(test_asset_api PRIVATE Alpha::ResourceManagement)
add_dependencies(test_asset_api AlphaResources AlphaLua PaletteLoader1 PaletteLoader2)

if(ALPHA_LUA_HINTS)
    set(hints "${CMAKE_CURRENT_BINARY_DIR}/hints/AlphaEngine.lua")
    alpha_lua_hints(test_asset_api engine "${hints}" ASSET_MODULES PaletteLoader1)
    add_test(NAME asset_api_hints COMMAND "${CMAKE_COMMAND}"
        "-DHINTS=${hints}" "-DGENERATOR=$<TARGET_FILE:Alpha::Tool>"
        "-DTEMPLATE=${PROJECT_SOURCE_DIR}/src/cmake/scripts/LuaEngine.lua.in"
        "-DMODULE=$<TARGET_FILE:PaletteLoader1>" -P "${CMAKE_CURRENT_SOURCE_DIR}/hints.cmake")
endif()
