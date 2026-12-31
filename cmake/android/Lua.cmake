include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/LuaJIT.cmake")

# The game compiles its portable bindings with its own C++ ABI and NDK.
# Keep vanilla 5.1 available for clients without the host LuaJIT build tools.
function(alpha_install_android_lua package_dir)
    alpha_install_android_luajit("${package_dir}")
    set(module src/modules/lua)
    install(FILES ${module}/portable/PortableLua.hpp DESTINATION include/Alpha/Engine)
    install(FILES ${module}/Lifecycle.hpp external/preloaded/cmakelibs/lua-5.1.5.tar.gz
        DESTINATION ${package_dir}/android/lua)
    foreach(file IN ITEMS PortableLua.cpp PortableLua.hpp PortableError.hpp PortableState.cpp Widgets.lua LiveBindings.lua)
        install(FILES ${module}/portable/${file} DESTINATION ${package_dir}/android/lua/portable)
    endforeach()
endfunction()

function(alpha_android_lua target)
    if(NOT TARGET AlphaAndroidLua)
        if(NOT CMAKE_C_COMPILER_LOADED)
            message(FATAL_ERROR "Android Lua requires project(... LANGUAGES C CXX)")
        endif()
        set(module "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/lua")
        add_library(AlphaAndroidLua STATIC
            "${module}/portable/PortableLua.cpp" "${module}/portable/PortableState.cpp")
        if(ALPHA_ANDROID_LUAJIT)
            alpha_android_luajit(AlphaAndroidLua)
            target_compile_definitions(AlphaAndroidLua PUBLIC ALPHA_ANDROID_LUAJIT=1
                PRIVATE "$<$<CONFIG:Release>:ALPHA_GAME_JIT=1>")
        else()
            include(FetchContent)
            FetchContent_Declare(alpha_lua51
                URL "${module}/lua-5.1.5.tar.gz"
                URL_HASH SHA256=2640fc56a795f29d28ef15e13c34a47e223960b0240e8cb0a82d9b0738695333
                DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
            FetchContent_MakeAvailable(alpha_lua51)
            set(core "${alpha_lua51_SOURCE_DIR}/src")
            foreach(unit IN ITEMS api auxlib code debug do dump func gc lex mem object opcodes parser state string table tm undump vm zio)
                target_sources(AlphaAndroidLua PRIVATE "${core}/l${unit}.c")
            endforeach()
            target_include_directories(AlphaAndroidLua PRIVATE "${core}")
            target_compile_definitions(AlphaAndroidLua PRIVATE ALPHA_LUA51=1)
            configure_file("${alpha_lua51_SOURCE_DIR}/COPYRIGHT" "${CMAKE_CURRENT_BINARY_DIR}/Lua-LICENSE.txt" COPYONLY)
        endif()
        target_include_directories(AlphaAndroidLua PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../../include")
        target_compile_definitions(AlphaAndroidLua PUBLIC ALPHA_PORTABLE_LUA=1
            PRIVATE ALPHA_STATIC_ENGINE=1 ALPHA_PACKED_GAME=1 ALPHA_EMBEDDED=1)
        target_compile_options(AlphaAndroidLua PRIVATE -fno-strict-aliasing -ffunction-sections -fdata-sections
            "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-fsigned-char>")
        set_target_properties(AlphaAndroidLua PROPERTIES POSITION_INDEPENDENT_CODE ON
            C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
    endif()
    target_link_libraries(${target} PUBLIC AlphaAndroidLua)
endfunction()
