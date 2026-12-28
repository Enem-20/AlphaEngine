function(alpha_luajit_generators source output revision)
    set(src "${source}/src")
    set(dynasm "${source}/dynasm")
    add_executable(AlphaMiniLua "${src}/host/minilua.c")
    target_link_libraries(AlphaMiniLua PRIVATE m)
    add_custom_command(OUTPUT "${output}/luajit.h"
        COMMAND AlphaMiniLua host/genversion.lua luajit_rolling.h "${revision}" "${output}/luajit.h"
        DEPENDS AlphaMiniLua "${src}/host/genversion.lua" "${src}/luajit_rolling.h" "${revision}"
        WORKING_DIRECTORY "${src}" VERBATIM)
    add_custom_command(OUTPUT "${output}/buildvm_arch.h"
        COMMAND AlphaMiniLua "${dynasm}/dynasm.lua" -D ENDIAN_LE -D P64 -D JIT -D FFI
            -D FPU -D HFABI -D VER= -D WIN -o "${output}/buildvm_arch.h" vm_x64.dasc
        DEPENDS AlphaMiniLua "${src}/vm_x64.dasc" "${dynasm}/dynasm.lua"
            "${dynasm}/dasm_x64.lua" "${dynasm}/dasm_x86.lua"
        WORKING_DIRECTORY "${src}" VERBATIM)

    file(GLOB generators CONFIGURE_DEPENDS "${src}/host/buildvm*.c")
    add_executable(AlphaBuildVM ${generators} "${output}/buildvm_arch.h" "${output}/luajit.h")
    target_include_directories(AlphaBuildVM PRIVATE "${output}" "${src}")
    foreach(tool IN ITEMS AlphaMiniLua AlphaBuildVM)
        set_target_properties(${tool} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${output}/host")
        target_compile_options(${tool} PRIVATE -O0)
    endforeach()
endfunction()

function(alpha_luajit_definitions src output result)
    set(libs lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c
        lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c lib_buffer.c)
    list(TRANSFORM libs PREPEND "${src}/")
    set(generated "${output}/lj_vm.o")
    add_custom_command(OUTPUT "${output}/lj_vm.o"
        COMMAND AlphaBuildVM -m peobj -o "${output}/lj_vm.o" DEPENDS AlphaBuildVM VERBATIM)
    set_source_files_properties("${output}/lj_vm.o" PROPERTIES EXTERNAL_OBJECT TRUE)
    foreach(mode IN ITEMS bcdef ffdef libdef recdef folddef)
        if(mode STREQUAL "folddef")
            set(inputs "${src}/lj_opt_fold.c")
        else()
            set(inputs ${libs})
        endif()
        set(header "${output}/lj_${mode}.h")
        add_custom_command(OUTPUT "${header}"
            COMMAND AlphaBuildVM -m ${mode} -o "${header}" ${inputs}
            DEPENDS AlphaBuildVM ${inputs} VERBATIM)
        list(APPEND generated "${header}")
    endforeach()
    set(${result} "${generated}" PARENT_SCOPE)
endfunction()

function(alpha_build_luajit_windows source build)
    set(output "${build}/win64")
    file(MAKE_DIRECTORY "${output}")
    alpha_luajit_generators("${source}" "${output}" "${build}/.relver")
    alpha_luajit_definitions("${source}/src" "${output}" generated)
    file(GLOB sources CONFIGURE_DEPENDS "${source}/src/lj_*.c" "${source}/src/lib_*.c")
    add_library(AlphaLuaJITBuild SHARED ${sources} ${generated})
    set_target_properties(AlphaLuaJITBuild PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${output}" ARCHIVE_OUTPUT_DIRECTORY "${output}"
        PREFIX "" OUTPUT_NAME lua51 ARCHIVE_OUTPUT_NAME luajit-5.1)
    target_include_directories(AlphaLuaJITBuild PRIVATE "${output}" "${source}/src")
    target_compile_definitions(AlphaLuaJITBuild PRIVATE LUA_BUILD_AS_DLL _FILE_OFFSET_BITS=64 _LARGEFILE_SOURCE)
    target_compile_options(AlphaLuaJITBuild PRIVATE -O2 -fomit-frame-pointer -U_FORTIFY_SOURCE)
    target_link_libraries(AlphaLuaJITBuild PRIVATE m)
    add_custom_command(TARGET AlphaLuaJITBuild POST_BUILD
        COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:AlphaLuaJITBuild>" VERBATIM)

    add_library(AlphaLuaJIT SHARED IMPORTED GLOBAL)
    set_target_properties(AlphaLuaJIT PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${output};${source}/src"
        IMPORTED_LOCATION "${output}/lua51.dll" IMPORTED_IMPLIB "${output}/libluajit-5.1.dll.a")
    foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES)
        string(TOUPPER "${config}" key)
        set_target_properties(AlphaLuaJIT PROPERTIES
            IMPORTED_LOCATION_${key} "${output}/${config}/lua51.dll"
            IMPORTED_IMPLIB_${key} "${output}/${config}/libluajit-5.1.dll.a")
    endforeach()
endfunction()
