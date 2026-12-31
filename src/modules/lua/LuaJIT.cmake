function(alpha_build_luajit source)
    set(build "${PROJECT_BINARY_DIR}/external/LuaJIT")

    # The submodule's .git file is relative to its checkout, so do not copy
    # it into the build tree. Supply the same version as git archive instead.
    if(EXISTS "${source}/.git")
        find_program(git NAMES git NO_CMAKE_FIND_ROOT_PATH REQUIRED)
        execute_process(COMMAND "${git}" -C "${source}" show -s --format=%ct HEAD
            OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        file(CONFIGURE OUTPUT "${build}/.relver" CONTENT "${revision}\n")
    else()
        configure_file("${source}/.relver" "${build}/.relver" COPYONLY)
    endif()
    install(FILES "${source}/COPYRIGHT" DESTINATION licenses RENAME LuaJIT.txt)
    if(CMAKE_HOST_WIN32 AND ALPHA_MINGW_X64 AND NOT CMAKE_CROSSCOMPILING)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/LuaJITWindows.cmake")
        alpha_build_luajit_windows("${source}" "${build}")
        alpha_luajit_runtime("$<TARGET_FILE:AlphaLuaJITBuild>" "$<TARGET_LINKER_FILE:AlphaLuaJITBuild>")
    else()
        alpha_build_luajit_make("${source}" "${build}")
    endif()
endfunction()

function(alpha_luajit_runtime dll implib)
    add_custom_target(AlphaLuaJITRuntime
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${alpha_runtime_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dll}" "${alpha_runtime_dir}/lua51.dll"
        DEPENDS AlphaLuaJITBuild VERBATIM)
    add_dependencies(AlphaLuaJIT AlphaLuaJITRuntime)
    install(FILES "${dll}" DESTINATION bin)
    if(NOT ALPHA_DYNAMIC_MODULES)
        install(FILES "${implib}" DESTINATION lib)
    endif()
endfunction()

function(alpha_build_luajit_make source build)
    file(MAKE_DIRECTORY "${build}/src")
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${source}/src/*" "${source}/dynasm/*")
    set(env)
    set(runtime "")
    set(args "TARGET_SYS=${CMAKE_SYSTEM_NAME}")
    if(CMAKE_HOST_WIN32)
        include("${PROJECT_SOURCE_DIR}/cmake/scripts/WindowsMSYS.cmake")
        alpha_windows_msys(msys)
        set(ALPHA_LUAJIT_MAKE "${msys}/usr/bin/make.exe")
        list(APPEND env --modify "PATH=path_list_prepend:${msys}/usr/bin")
        list(APPEND args HOST_SYS=Windows HOST_MSYS=mingw)
    else()
        find_program(ALPHA_LUAJIT_MAKE NAMES gmake make NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    endif()
    if(NOT CMAKE_CROSSCOMPILING)
        set(host_cc "${CMAKE_C_COMPILER}")
    elseif(ALPHA_LUAJIT_HOST_CC)
        set(host_cc "${ALPHA_LUAJIT_HOST_CC}")
    elseif(ALPHA_HOST_C_COMPILER)
        set(host_cc "${ALPHA_HOST_C_COMPILER}")
    else()
        find_program(host_cc NAMES cc gcc NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    endif()

    # The Makefile expands these values in both recipes and shell expressions.
    # Quote individual paths and keep the host and target toolchains separate.
    list(APPEND args "CC=\"${CMAKE_C_COMPILER}\"" "HOST_CC=\"${host_cc}\"")

    if(ALPHA_MINGW_X64)
        set(dll "${build}/src/lua51.dll")
        set(implib "${build}/src/libluajit-5.1.dll.a")
        set(outputs "${dll}" "${implib}")
        list(APPEND args BUILDMODE=dynamic "TARGET_STRIP=\"${CMAKE_STRIP}\" --strip-unneeded" lua51.dll)
        add_library(AlphaLuaJIT SHARED IMPORTED GLOBAL)
        set_target_properties(AlphaLuaJIT PROPERTIES IMPORTED_LOCATION "${dll}" IMPORTED_IMPLIB "${implib}")
    else()
        set(outputs "${build}/src/libluajit.a")
        set(cflags "-fPIC")
        if(CMAKE_SYSROOT)
            string(APPEND cflags " --sysroot=\"${CMAKE_SYSROOT}\"")
            # The upstream Makefile does not inherit CMake's include flags.
            if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND EXISTS "${CMAKE_SYSROOT}/usr/include/x86_64-linux-gnu/bits")
                string(APPEND cflags " -isystem \"${CMAKE_SYSROOT}/usr/include/x86_64-linux-gnu\"")
            endif()
        endif()
        list(APPEND args "TARGET_CFLAGS=${cflags}")
        if(ALPHA_DYNAMIC_MODULES AND TARGET AlphaPortableLua AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
                AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8
                AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # Share one LuaJIT build across both VMs. A private SONAME prevents
            # fallback to a distribution's LuaJIT with different build options.
            set(runtime libluajit-alpha.so.2)
            set(outputs "${build}/src/${runtime}")
            set(link_flags "${CMAKE_SHARED_LINKER_FLAGS}")
            if(CMAKE_SYSROOT)
                string(PREPEND link_flags "--sysroot=\"${CMAKE_SYSROOT}\" ${CMAKE_C_FLAGS} ")
            endif()
            list(APPEND args BUILDMODE=dynamic "LUAJIT_SO=${runtime}" "TARGET_SONAME=${runtime}"
                "TARGET_SHLDFLAGS=${link_flags}" TARGET_STRIP=: "${runtime}")
            add_library(AlphaLuaJIT SHARED IMPORTED GLOBAL)
            set_target_properties(AlphaLuaJIT PROPERTIES IMPORTED_LOCATION "${outputs}" IMPORTED_SONAME "${runtime}")
            # The portable interpreter crosses the Lua C API on every update.
            target_compile_options(AlphaPortableLua PRIVATE -fno-plt)
            install(FILES "${outputs}" DESTINATION bin)
        else()
            list(APPEND args BUILDMODE=static "TARGET_AR=\"${CMAKE_AR}\" rcs" libluajit.a)
            add_library(AlphaLuaJIT STATIC IMPORTED GLOBAL)
            set_target_properties(AlphaLuaJIT PROPERTIES IMPORTED_LOCATION "${outputs}")
            if(NOT ALPHA_DYNAMIC_MODULES)
                install(FILES "${outputs}" DESTINATION lib)
            endif()
        endif()
    endif()
    set_target_properties(AlphaLuaJIT PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${build}/src")
    add_custom_command(OUTPUT ${outputs} BYPRODUCTS "${build}/src/luajit.h"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${source}/src" "${build}/src"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${source}/dynasm" "${build}/dynasm"
        COMMAND "${CMAKE_COMMAND}" -E env ${env} -- "${ALPHA_LUAJIT_MAKE}" -C "${build}/src" ${args}
        DEPENDS ${inputs} "${build}/.relver" VERBATIM)
    add_custom_target(AlphaLuaJITBuild DEPENDS ${outputs})
    if(ALPHA_MINGW_X64)
        alpha_luajit_runtime("${dll}" "${implib}")
    elseif(runtime)
        add_custom_target(AlphaLuaJITRuntime
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${alpha_runtime_dir}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${outputs}" "${alpha_runtime_dir}/${runtime}"
            DEPENDS AlphaLuaJITBuild VERBATIM)
        add_dependencies(AlphaLuaJIT AlphaLuaJITRuntime)
    else()
        add_dependencies(AlphaLuaJIT AlphaLuaJITBuild)
    endif()
endfunction()
