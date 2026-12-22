# Build LuaJIT from its upstream Makefile. The generators (minilua, buildvm)
# run on the host even when the resulting Lua library is for another OS.
function(alpha_build_luajit source)
    set(build "${PROJECT_BINARY_DIR}/external/LuaJIT")
    file(MAKE_DIRECTORY "${build}/src")
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${source}/src/*" "${source}/dynasm/*")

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

    set(env)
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
        install(FILES "${dll}" DESTINATION bin)
        if(NOT ALPHA_DYNAMIC_MODULES)
            install(FILES "${implib}" DESTINATION lib)
        endif()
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
        list(APPEND args BUILDMODE=static "TARGET_CFLAGS=${cflags}" "TARGET_AR=\"${CMAKE_AR}\" rcs" libluajit.a)
        add_library(AlphaLuaJIT STATIC IMPORTED GLOBAL)
        set_target_properties(AlphaLuaJIT PROPERTIES IMPORTED_LOCATION "${outputs}")
        if(NOT ALPHA_DYNAMIC_MODULES)
            install(FILES "${outputs}" DESTINATION lib)
        endif()
    endif()
    set_target_properties(AlphaLuaJIT PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${build}/src")
    add_custom_command(OUTPUT ${outputs} BYPRODUCTS "${build}/src/luajit.h"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${source}/src" "${build}/src"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${source}/dynasm" "${build}/dynasm"
        COMMAND "${CMAKE_COMMAND}" -E env ${env} -- "${ALPHA_LUAJIT_MAKE}" -C "${build}/src" ${args}
        DEPENDS ${inputs} "${build}/.relver" VERBATIM)
    add_custom_target(AlphaLuaJITBuild DEPENDS ${outputs})
    add_dependencies(AlphaLuaJIT AlphaLuaJITBuild)
    if(ALPHA_MINGW_X64)
        add_custom_target(AlphaLuaJITRuntime
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${alpha_runtime_dir}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dll}" "${alpha_runtime_dir}/lua51.dll"
            DEPENDS AlphaLuaJITBuild VERBATIM)
        add_dependencies(AlphaLuaJIT AlphaLuaJITRuntime)
    endif()
    install(FILES "${source}/COPYRIGHT" DESTINATION licenses RENAME LuaJIT.txt)
endfunction()
