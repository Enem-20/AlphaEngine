include_guard(GLOBAL)

function(alpha_install_android_luajit package_dir)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../external/submodules/cmakelibs/LuaJIT")
    if(NOT EXISTS "${source}/src/Makefile")
        message(STATUS "Android SDK without LuaJIT (submodule not initialized)")
        return()
    endif()
    set(dest "${package_dir}/android/luajit")
    install(FILES "${source}/COPYRIGHT" DESTINATION "${dest}")
    # Replace the submodule's relative Git pointer with the archive version.
    if(EXISTS "${source}/.git")
        find_program(git NAMES git NO_CMAKE_FIND_ROOT_PATH REQUIRED)
        execute_process(COMMAND "${git}" -C "${source}" show -s --format=%ct HEAD
            OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/luajit/.relver" CONTENT "${revision}\n")
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/luajit/.relver" DESTINATION "${dest}")
    else()
        install(FILES "${source}/.relver" DESTINATION "${dest}")
    endif()
    install(DIRECTORY "${source}/src" DESTINATION "${dest}" FILES_MATCHING
        PATTERN "Makefile" PATTERN "Makefile.dep" PATTERN "*.c" PATTERN "*.h" PATTERN "*.hpp"
        PATTERN "genversion.lua" PATTERN "vm_arm*.dasc" PATTERN "jit" EXCLUDE
        PATTERN "luajit.c" EXCLUDE REGEX "/lj_(emit|asm|target)_(mips|ppc|x86)[.]h$" EXCLUDE)
    install(DIRECTORY "${source}/dynasm" DESTINATION "${dest}" FILES_MATCHING
        PATTERN "dynasm.lua" PATTERN "dasm_proto.h" PATTERN "dasm_arm*.h" PATTERN "dasm_arm*.lua")
endfunction()

function(alpha_android_luajit target)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/luajit")
    set(build "${CMAKE_CURRENT_BINARY_DIR}/luajit")
    if(NOT EXISTS "${source}/src/Makefile")
        message(FATAL_ERROR "Reinstall the Android SDK with the LuaJIT submodule initialized")
    endif()
    if(NOT ALPHA_ANDROID_GCC_C)
        message(FATAL_ERROR "Call alpha_android_gcc(prefix C) before building Android LuaJIT")
    endif()
    find_program(ALPHA_LUAJIT_MAKE NAMES gmake make NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    find_program(ALPHA_LUAJIT_HOST_CC NAMES cc gcc NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    set(host "\"${ALPHA_LUAJIT_HOST_CC}\"")
    # buildvm runs on the host but must use the target's pointer width.
    if(ANDROID_ABI STREQUAL "armeabi-v7a")
        string(APPEND host " -m32")
    endif()
    configure_file("${source}/COPYRIGHT" "${CMAKE_CURRENT_BINARY_DIR}/Lua-LICENSE.txt" COPYONLY)
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${source}/src/*" "${source}/dynasm/*")
    set(archive "${build}/src/libluajit.a")
    # The bindings use -fno-exceptions. Use LuaJIT's internal unwinder. API 21
    # on ARMv7 also lacks the large-file entry points enabled by upstream.
    add_custom_command(OUTPUT "${archive}" BYPRODUCTS "${build}/src/luajit.h"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${source}" "${build}"
        # CMake tracks flag and API changes. The nested Makefile does not
        # track them and must rebuild its objects when this command reruns.
        COMMAND "${ALPHA_LUAJIT_MAKE}" -B -C "${build}/src" BUILDMODE=static TARGET_SYS=Linux
            "HOST_CC=${host}" "CC=\"${ALPHA_ANDROID_GCC_C}\"" "TARGET_AR=\"${CMAKE_AR}\" rcs"
            "XCFLAGS=-DLUAJIT_DISABLE_FFI -DLUAJIT_NO_UNWIND" TARGET_LFSFLAGS=
            "TARGET_CFLAGS=${ALPHA_ANDROID_GCC_CFLAGS} -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections"
            libluajit.a
        DEPENDS ${inputs} "${source}/.relver" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}" VERBATIM)
    add_custom_target(AlphaAndroidLuaJITBuild DEPENDS "${archive}")
    file(MAKE_DIRECTORY "${build}/src")
    add_library(AlphaAndroidLuaJIT STATIC IMPORTED)
    set_target_properties(AlphaAndroidLuaJIT PROPERTIES IMPORTED_LOCATION "${archive}"
        INTERFACE_INCLUDE_DIRECTORIES "${build}/src" INTERFACE_LINK_LIBRARIES "m;dl")
    # LuaJIT marks the Lua API default-visible even under -fvisibility=hidden.
    target_link_options(AlphaAndroidLuaJIT INTERFACE "LINKER:--exclude-libs,libluajit.a")
    add_dependencies(AlphaAndroidLuaJIT AlphaAndroidLuaJITBuild)
    target_link_libraries(${target} PRIVATE AlphaAndroidLuaJIT)
endfunction()
