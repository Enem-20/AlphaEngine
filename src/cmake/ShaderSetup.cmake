option(ALPHA_FETCH_SHADER_TOOLS "Download the pinned shader tools on first use" ${PROJECT_IS_TOP_LEVEL})
set(alpha_shader_setup "")
if(ALPHA_FETCH_SHADER_TOOLS AND NOT ALPHA_SHADER_TOOLS_DIR AND NOT DEFINED ENV{ALPHA_SHADER_TOOLS_DIR})
    set(alpha_shader_setup "${CMAKE_COMMAND}" "-DALPHA_SHADER_TOOLS_DIR=${PROJECT_SOURCE_DIR}/build/shader-tools"
        -DALPHA_IF_MISSING=ON -P "${CMAKE_CURRENT_LIST_DIR}/scripts/shaders/ShaderTools.cmake")
endif()

function(alpha_prepare_shader_tools)
    alpha_shader_tools()
    if(alpha_shader_setup AND (NOT ALPHA_SLANGC OR NOT ALPHA_SPIRV_CROSS))
        execute_process(COMMAND ${alpha_shader_setup} COMMAND_ERROR_IS_FATAL ANY)
    endif()
endfunction()
