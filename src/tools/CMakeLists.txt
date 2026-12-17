cmake_minimum_required(VERSION 3.30)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(AlphaTool LANGUAGES CXX)
endif()

if(CMAKE_CROSSCOMPILING)
    include(ExternalProject)
    set(tool "${CMAKE_BINARY_DIR}/tools/AlphaTool")
    if(CMAKE_HOST_WIN32)
        string(APPEND tool ".exe")
    endif()
    ExternalProject_Add(AlphaToolHost SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
        BINARY_DIR "${CMAKE_BINARY_DIR}/tools/host"
        CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release "-DALPHA_TOOL_OUTPUT=${CMAKE_BINARY_DIR}/tools"
        BUILD_COMMAND "${CMAKE_COMMAND}" --build . --config Release
        BUILD_ALWAYS ON BUILD_BYPRODUCTS "${tool}" INSTALL_COMMAND "")
    add_executable(AlphaTool IMPORTED GLOBAL)
    set_target_properties(AlphaTool PROPERTIES IMPORTED_LOCATION "${tool}")
    add_dependencies(AlphaTool AlphaToolHost)
    install(PROGRAMS "${tool}" DESTINATION lib/cmake/tools)
else()
    if(NOT ALPHA_TOOL_OUTPUT)
        set(ALPHA_TOOL_OUTPUT "${CMAKE_BINARY_DIR}/tools")
    endif()
    set(json "${CMAKE_CURRENT_SOURCE_DIR}/../modules/json")
    foreach(header IN ITEMS Json Utf8)
        configure_file("${json}/${header}.hpp" "include/Alpha/Json/${header}.hpp" COPYONLY)
    endforeach()
    add_executable(AlphaTool main.cpp Components.cpp Hints.cpp Signatures.cpp LuaScripts.cpp
        Shader.cpp Shade.cpp Slang.cpp "${json}/Parser.cpp")
    target_compile_features(AlphaTool PRIVATE cxx_std_23)
    target_compile_options(AlphaTool PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-fno-exceptions>)
    target_include_directories(AlphaTool PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
    set_target_properties(AlphaTool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${ALPHA_TOOL_OUTPUT}/$<0:>"
        CXX_SCAN_FOR_MODULES OFF)
    install(TARGETS AlphaTool RUNTIME DESTINATION lib/cmake/tools)
endif()
add_executable(Alpha::Tool ALIAS AlphaTool)
