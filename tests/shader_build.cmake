cmake_minimum_required(VERSION 3.28...3.30)
if(NOT WORK OR NOT EXISTS "${TOOL}")
    message(FATAL_ERROR "Pass -DSCRIPTS=<scripts directory> and -DWORK=<test directory>")
endif()
string(RANDOM LENGTH 8 suffix)
get_filename_component(root "${WORK}/build ${suffix}" ABSOLUTE)
set(source "${root}/src/shaders/wave.test.shade")
set(compiled "${root}/compiled/shaders/wave.test.ashader")
set(deployed "${root}/bin/shaders/wave.test.ashader")
set(body [=[
vec4 shade(vec2 uv, vec4 tint) { return texture2D(albedo, uv) * tint; }
]=])
set(uniforms [=[
// uniform float ignored;
uniform vec3 rgb;
uniform float time;
uniform sampler2D mask;
uniform bool activeFlag;
uniform vec2 size;
uniform int mode;
]=])

function(compile fields expected)
    file(WRITE "${source}" "${fields}\n${body}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DTOOL=${TOOL}" "-DINPUT=${source}"
        "-DOUTPUT=${compiled}" "-DGLSLC=${ARGV2}" -P "${SCRIPTS}/shaders/CompileShader.cmake"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(expected STREQUAL "ok")
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Shader compilation failed: ${error}")
        endif()
    elseif(result EQUAL 0 OR NOT error MATCHES "${expected}")
        message(FATAL_ERROR "Expected shader failure matching '${expected}': ${error}")
    endif()
endfunction()

function(sync)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DASSETS=${root}/src" "-DSHADERS=${root}/compiled"
        "-DDEST=${root}/bin" "-DMANIFEST=${root}/assets.txt" -P "${SCRIPTS}/game/SyncAssets.cmake"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(ARGV0 STREQUAL "conflict")
        if(result EQUAL 0 OR NOT error MATCHES "Refusing to overwrite a local file")
            message(FATAL_ERROR "Expected a local shader conflict: ${error}")
        endif()
    elseif(NOT result EQUAL 0)
        message(FATAL_ERROR "Shader sync failed: ${error}")
    endif()
endfunction()

function(check_packet fields version)
    compile("${fields}" ok)
    file(READ "${compiled}" packet HEX)
    if(NOT packet MATCHES "^415348410${version}000000........................00000000")
        message(FATAL_ERROR "Expected a version ${version} portable shader")
    endif()
    if(GLSLC)
        compile("${fields}" ok "${GLSLC}")
        file(READ "${compiled}" vk HEX)
        string(SUBSTRING "${packet}" 48 -1 gl_body)
        string(FIND "${vk}" "${gl_body}0302230700000100" start)
        if(NOT start EQUAL 48 OR NOT vk MATCHES "^415348410${version}000000")
            message(FATAL_ERROR "Different shader metadata or missing Vulkan 1.0 bytecode")
        endif()
    endif()
    set(packet "${packet}" PARENT_SCOPE)
endfunction()

check_packet("${uniforms}" 1)
if(NOT packet MATCHES "^4153484101000000........06000000........00000000" OR
   NOT packet MATCHES "04000000000000000300000072676200000000030000000400000074696d65" OR
   NOT packet MATCHES "0600000000000000040000006d61736b02000000040000000a000000" OR
   NOT packet MATCHES "03000000060000000400000073697a650100000008000000040000006d6f6465")
    message(FATAL_ERROR "Unexpected portable shader layout")
endif()
set(small "uniform vec4 a; uniform vec4 b; uniform vec4 c;")
set(images "uniform sampler2D x; uniform sampler2D y; uniform sampler2D z;")
check_packet("${small} ${images}" 1)

check_packet("${small} uniform float d;" 2)
if(NOT packet MATCHES "000000000c0000000100000064")
    message(FATAL_ERROR "Incorrect scalar offset after three vec4 values")
endif()
set(images "${images} uniform sampler2D w;")
check_packet("${images}" 2)
if(NOT packet MATCHES "06000000030000000100000077")
    message(FATAL_ERROR "Incorrect index for fourth shader sampler")
endif()
check_packet("${images} uniform float t;" 2)
set(body [=[
vec4 shade(vec2 uv, vec4 tint) {
    float light = max(0.0, dot(normalize(alphaNormal), normalize(vec3(1.0) - alphaPosition)));
    return vec4(tint.rgb * light, tint.a) * texture2D(albedo, uv);
}
]=])
check_packet("" 1)
set(large "${uniforms} ${images}")
foreach(i RANGE 1 16)
    string(APPEND large "uniform vec4 param${i};")
endforeach()
check_packet("${large}" 2)
sync()
file(SHA256 "${deployed}" before)
compile("uniform float x; uniform int x;" "duplicate")
compile("uniform float albedo;" "Reserved")
compile("uniform mat4 m;" "Unsupported")
compile("uniform vec2 sizes[3];" "separate")
file(SHA256 "${compiled}" after)
if(NOT before STREQUAL after OR EXISTS "${root}/bin/shaders/wave.test.shade")
    message(FATAL_ERROR "Invalid edits must preserve compiled shaders and keep source files private")
endif()
compile("" ok)
file(WRITE "${deployed}" "local")
sync(conflict)
file(REMOVE "${deployed}")
sync()
file(REMOVE "${source}")
sync()
if(EXISTS "${deployed}")
    message(FATAL_ERROR "Retired shader still deployed")
endif()
file(REMOVE_RECURSE "${root}")
