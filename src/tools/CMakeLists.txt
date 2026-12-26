cmake_minimum_required(VERSION 3.28...3.30)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(AlphaTool LANGUAGES CXX)
endif()

option(ALPHA_BUILD_TOOL_FOR_TARGET
    "Build standalone AlphaTool for the selected target platform" OFF)

if(ALPHA_BUILD_TOOL_FOR_TARGET AND NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "ALPHA_BUILD_TOOL_FOR_TARGET requires standalone AlphaTool configuration")
endif()

if(CMAKE_CROSSCOMPILING AND NOT ALPHA_BUILD_TOOL_FOR_TARGET)
    include(ExternalProject)
    set(tool "${CMAKE_BINARY_DIR}/tools/AlphaTool")
    if(CMAKE_HOST_WIN32)
        string(APPEND tool ".exe")
    endif()
    if(NOT ALPHA_HOST_CXX_COMPILER)
        find_program(host_cxx NAMES g++ c++ clang++ NO_CMAKE_FIND_ROOT_PATH REQUIRED)
        set(ALPHA_HOST_CXX_COMPILER "${host_cxx}")
    endif()
    set(alpha_host_tool_args "-DCMAKE_CXX_COMPILER:FILEPATH=${ALPHA_HOST_CXX_COMPILER}")
    if(CMAKE_GENERATOR MATCHES "^Ninja")
        list(APPEND alpha_host_tool_args "-DCMAKE_MAKE_PROGRAM:FILEPATH=${CMAKE_MAKE_PROGRAM}")
    endif()

    ExternalProject_Add(AlphaToolHost SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
        BINARY_DIR "${CMAKE_BINARY_DIR}/tools/host"
        CMAKE_ARGS ${alpha_host_tool_args} -DCMAKE_BUILD_TYPE=Release "-DALPHA_TOOL_OUTPUT=${CMAKE_BINARY_DIR}/tools"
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
    set(templates "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake")
    include("${templates}/CanvasSyntax.cmake")
    foreach(layout IN ITEMS Canvas EditorCanvas)
        set(input "${templates}/${layout}.hpp.in")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
        file(READ "${input}" ${layout}Template)
    endforeach()
    configure_file(CanvasTemplates.hpp.in include/CanvasTemplates.hpp @ONLY)
    add_executable(AlphaTool main.cpp Canvas.cpp Components.cpp Hints.cpp Signatures.cpp LuaScripts.cpp
        Shader.cpp Shade.cpp Slang.cpp "${json}/Parser.cpp" "${json}/Serializer.cpp")
    target_compile_features(AlphaTool PRIVATE cxx_std_23)
    target_compile_options(AlphaTool PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-fno-exceptions>)
    target_include_directories(AlphaTool PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
    set_target_properties(AlphaTool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${ALPHA_TOOL_OUTPUT}/$<0:>"
        CXX_SCAN_FOR_MODULES OFF)
    # Host tools are invoked by Ninja and by consumers of relocated SDKs.
    if(MINGW)
        target_link_options(AlphaTool PRIVATE -static)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(AlphaTool PRIVATE -static-libstdc++ -static-libgcc)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ALPHA_BUNDLE_RUNTIME)
        set_target_properties(AlphaTool PROPERTIES
            INSTALL_RPATH "$ORIGIN/../../../bin"
            INSTALL_RPATH_USE_LINK_PATH FALSE)
    endif()
    install(TARGETS AlphaTool RUNTIME DESTINATION lib/cmake/tools)
endif()
add_executable(Alpha::Tool ALIAS AlphaTool)
