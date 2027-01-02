# Emit a freestanding header. The project can provide a C++ host-side adapter
# for custom components, without linking a parser or image codec on the 68000.
function(alpha_md_scene_2d name)
    cmake_parse_arguments(PARSE_ARGV 1 scene "" "ASSETS;SCENE;ADAPTER;PROJECT;ROOT" "DEPENDS")
    if(scene_UNPARSED_ARGUMENTS OR NOT scene_SCENE OR NOT scene_ASSETS OR NOT name MATCHES "^[a-zA-Z][a-zA-Z0-9_]*$")
        message(FATAL_ERROR "Usage: alpha_md_scene_2d(Name ASSETS directory SCENE file [ADAPTER header] [DEPENDS files...])")
    endif()
    set(dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(support "${dir}/support")
    if(NOT EXISTS "${support}/Alpha/Json/Parser.cpp")
        set(support "${AlphaEngine_BINARY_DIR}/scene-host")
    endif()
    set(json "${support}/Alpha/Json")
    get_filename_component(assets "${scene_ASSETS}" ABSOLUTE)
    get_filename_component(input "${scene_SCENE}" ABSOLUTE)
    set(tool AlphaScene2D)
    set(main "${dir}/Main.cpp")
    if(scene_ADAPTER)
        get_filename_component(adapter "${scene_ADAPTER}" ABSOLUTE)
        set(tool "AlphaScene2D_${name}")
        set(main "${CMAKE_CURRENT_BINARY_DIR}/${tool}.cpp")
        file(CONFIGURE OUTPUT "${main}" CONTENT
            "#define ALPHA_SCENE_ADAPTER \"${adapter}\"\n#include \"Main.cpp\"\n" @ONLY)
        list(APPEND scene_DEPENDS "${adapter}")
    endif()
    alpha_md_host_tool(${tool} "${main}" "${dir}/Main.cpp" "${dir}/Scene.hpp"
        "${support}/Alpha/Engine/Authoring/NetworkTemplates.hpp"
        "${support}/Alpha/Engine/Authoring/TileEdits.hpp"
        "${dir}/Graphics.hpp" "${dir}/Bake.hpp" "${dir}/Project.hpp" "${support}/stb_image.h"
        "${json}/Json.hpp" "${json}/Decimal.hpp" "${json}/Utf8.hpp" ${scene_DEPENDS}
        CXX23 INCLUDES "${support}" "${dir}" SOURCES "${json}/Parser.cpp")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/${name}.hpp")
    set(video "${CMAKE_CURRENT_BINARY_DIR}/${name}.mdvideo")
    set(patterns "${CMAKE_CURRENT_BINARY_DIR}/${name}.mdtiles")
    # Source art stays untouched. Adding or removing an override also
    # changes the command, forcing an incremental rebuild.
    if(NOT scene_ROOT)
        set(scene_ROOT "${PROJECT_SOURCE_DIR}")
    endif()
    set(project_args "")
    if(scene_PROJECT)
        set(project_args --project "${scene_PROJECT}")
    endif()
    file(GLOB patch CONFIGURE_DEPENDS LIST_DIRECTORIES FALSE "${scene_ROOT}/retro/${name}.mdedit")
    add_custom_command(OUTPUT "${output}" "${video}" "${patterns}"
        COMMAND "$<TARGET_FILE:${tool}>" "${assets}" "${input}" "${name}" "${output}" "${video}" "${patterns}" ${patch} ${project_args}
        DEPENDS "${input}" ${tool}Build "$<TARGET_FILE:${tool}>" ${patch} ${scene_PROJECT}
        DEPFILE "${output}.d" VERBATIM)
    add_custom_target(${name}Scene DEPENDS "${output}" "${video}" "${patterns}")
endfunction()
