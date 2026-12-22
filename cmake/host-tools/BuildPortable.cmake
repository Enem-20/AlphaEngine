cmake_minimum_required(VERSION 3.28)
get_filename_component(engine "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${engine}/cmake/scripts/ManagedInputs.cmake")
include("${engine}/cmake/scripts/shaders/CopyShaderTools.cmake")
include("${engine}/cmake/toolchains/sources/Portable.cmake")
set(dir "${WORK}/host-${HOST}")
set(shaders "${dir}/shaders")
set(root "${dir}/install")
alpha_project_version("${engine}/cmake" version)
if(EXISTS "${OUTPUT}" AND EXISTS "${OUTPUT}.sha256")
    file(SHA256 "${OUTPUT}" sha)
    file(STRINGS "${OUTPUT}.sha256" expected LIMIT_COUNT 1)
    if(NOT sha STREQUAL expected)
        message(FATAL_ERROR "Local host package checksum mismatch: ${OUTPUT}")
    endif()
    return()
endif()
set(cross)
set(suffix "")
alpha_require_project_rules("${HOST}" host_tools)
alpha_project_step("${HOST}" host_tools)
file(MAKE_DIRECTORY "${dir}")
execute_process(COMMAND "${CMAKE_COMMAND}" "-DALPHA_SHADER_TOOLS_DIR=${shaders}"
    "-DALPHA_SHADER_TOOLS_JOBS=${JOBS}" "-DALPHA_SHADER_SOURCE_CACHE=${WORK}/downloads"
    "-DALPHA_GENERATOR_ROOT=${NATIVE}"
    "-DALPHA_SHADER_HOST_CC=${cc}" "-DALPHA_SHADER_HOST_CXX=${cxx}"
    "-DALPHA_HOST_CROSS_WINDOWS=${ALPHA_HOST_CROSS_WINDOWS}" -DALPHA_PORTABLE_SOURCE=ON
    -P "${engine}/cmake/scripts/shaders/ShaderTools.cmake"
    WORKING_DIRECTORY "${dir}" COMMAND_ERROR_IS_FATAL ANY)
alpha_copy_shader_tools("${shaders}" "${root}")
if(NOT ALPHA_SHADER_TOOLS_COPIED)
    message(FATAL_ERROR "Incomplete portable shader tools: ${shaders}")
endif()
set(flags ${cross} -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=${cc}" "-DCMAKE_CXX_COMPILER=${cxx}"
    "-DCMAKE_EXE_LINKER_FLAGS=${link}" -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
execute_process(COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${engine}/src/tools" -B "${dir}/alpha" ${flags}
    -DALPHA_BUILD_TOOL_FOR_TARGET=ON "-DALPHA_TOOL_OUTPUT=${root}/bin" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}/alpha" --parallel "${JOBS}"
    COMMAND_ERROR_IS_FATAL ANY)
include("${CMAKE_CURRENT_LIST_DIR}/recipes/PlayStation.cmake")
alpha_portable_ps1_tools("${root}" "${dir}" "${WORK}/downloads" "${suffix}" "${JOBS}" ${flags})
execute_process(COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" "-DHOST=${HOST}"
    -P "${CMAKE_CURRENT_LIST_DIR}/PortableManifest.cmake" COMMAND_ERROR_IS_FATAL ANY)
validate_host("${root}" "${HOST}" "${version}")
file(GLOB entries RELATIVE "${root}" "${root}/*")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${OUTPUT}.tmp" ${entries}
    WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${OUTPUT}.tmp" digest)
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
file(WRITE "${OUTPUT}.sha256" "${digest}\n")
