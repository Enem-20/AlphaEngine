alpha_library(AlphaPortableLua PortableLua PORTABLE PortableLua.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Widgets.lua")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Widgets.lua" widgets)
file(CONFIGURE OUTPUT Widgets.inc CONTENT "R\"ALPHA(${widgets})ALPHA\"" @ONLY)
target_include_directories(AlphaPortableLua PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(AlphaPortableLua PUBLIC AlphaSDK)
target_compile_definitions(AlphaPortableLua PUBLIC ALPHA_PORTABLE_LUA=1)
configure_file(PortableLua.hpp "${PROJECT_BINARY_DIR}/sdk/include/Alpha/Engine/PortableLua.hpp" COPYONLY)

if(ALPHA_PLATFORM STREQUAL "PS1")
    set(ALPHA_LUA51_SOURCE_DIR "" CACHE PATH "Local Lua 5.1.5 source tree")
    if(NOT ALPHA_LUA51_SOURCE_DIR)
        include(FetchContent)
        FetchContent_Declare(alpha_lua51
            URL "${PROJECT_SOURCE_DIR}/external/preloaded/cmakelibs/lua-5.1.5.tar.gz"
            URL_HASH SHA256=2640fc56a795f29d28ef15e13c34a47e223960b0240e8cb0a82d9b0738695333
            DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
        FetchContent_MakeAvailable(alpha_lua51)
        set(ALPHA_LUA51_SOURCE_DIR "${alpha_lua51_SOURCE_DIR}")
    endif()
    set(core "${ALPHA_LUA51_SOURCE_DIR}/src")
    foreach(unit IN ITEMS api code debug do dump func gc lex mem object opcodes parser state string table tm undump vm zio)
        target_sources(AlphaPortableLua PRIVATE "${core}/l${unit}.c")
    endforeach()
    target_sources(AlphaPortableLua PRIVATE ps1/LibC.c)
    target_include_directories(AlphaPortableLua PRIVATE "${core}" ps1)
    target_compile_definitions(AlphaPortableLua PRIVATE "$<$<COMPILE_LANGUAGE:C>:LUA_USER_H=\"LuaPort.h\">"
        "$<$<COMPILE_LANGUAGE:C>:strtod=alphaLuaDecimal;floor=alphaLuaFloor;pow=alphaLuaPower>")
    target_compile_options(AlphaPortableLua PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-include;${CMAKE_CURRENT_SOURCE_DIR}/ps1/LibC.h;-Werror=implicit-function-declaration>"
        -fno-strict-aliasing)
    set_target_properties(AlphaPortableLua PROPERTIES PSN00BSDK_TARGET_TYPE EXECUTABLE_GPREL)
    configure_file("${ALPHA_LUA51_SOURCE_DIR}/COPYRIGHT" "${PROJECT_BINARY_DIR}/bin/Lua-LICENSE.txt" COPYONLY)
endif()

# Only older SDKs need the pre-generated bindings.
get_target_property(features AlphaSDK INTERFACE_COMPILE_FEATURES)
if("cxx_std_26" IN_LIST features AND
        (ALPHA_FLAG_REFLECTION OR ALPHA_NATIVE_REFLECTION OR
         (ALPHA_PLATFORM STREQUAL "PS1" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")))
    return()
endif()
cmake_path(SET transform NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../../contracts/Transform.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${transform}")
file(STRINGS "${transform}" vectors REGEX "^[ \t]+Vec3 +[A-Za-z_]")
set(bindings "")
foreach(vector IN LISTS vectors)
    string(REGEX MATCH "Vec3 +([A-Za-z_][A-Za-z0-9_]*)" ignored "${vector}")
    set(name "${CMAKE_MATCH_1}")
    string(SUBSTRING "${name}" 0 1 initial)
    string(TOUPPER "${initial}" initial)
    string(SUBSTRING "${name}" 1 -1 suffix)
    string(APPEND bindings "bindVector(vm, target.${name}, \"${name}\", \"set${initial}${suffix}\");\n")
endforeach()
if(NOT bindings)
    message(FATAL_ERROR "No Transform vectors discovered")
endif()
file(CONFIGURE OUTPUT Transform.inc CONTENT "${bindings}" @ONLY)
