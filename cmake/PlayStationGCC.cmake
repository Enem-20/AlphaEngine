if(NOT ALPHA_PS1_ROOT)
    set(ALPHA_PS1_ROOT "${PSN00BSDK_TC}")
endif()
# The vendor SDK supplies platform libraries, not the compiler. Its
# initial find_program() must see the selected GCC installation too.
if(ALPHA_PS1_GXX)
    get_filename_component(alpha_ps1_driver_dir "${ALPHA_PS1_GXX}" DIRECTORY)
    get_filename_component(alpha_ps1_compiler_root "${alpha_ps1_driver_dir}" DIRECTORY)
    set(PSN00BSDK_TC "${alpha_ps1_compiler_root}" CACHE PATH "MIPS compiler prefix" FORCE)
    set(PSN00BSDK_TC "${alpha_ps1_compiler_root}")
    set(PSN00BSDK_LIBS "${ALPHA_PS1_ROOT}/lib/libpsn00b" CACHE PATH "PSn00bSDK platform libraries" FORCE)
    set(PSN00BSDK_LIBS "${ALPHA_PS1_ROOT}/lib/libpsn00b")
endif()
include("${ALPHA_PS1_ROOT}/lib/libpsn00b/cmake/sdk.cmake")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ALPHA_PS1_ROOT ALPHA_PS1_GXX ALPHA_MSYS2_ROOT)
if(CMAKE_HOST_WIN32 AND ALPHA_MSYS2_ROOT)
    set(msys_bin "${ALPHA_MSYS2_ROOT}/usr/bin")
    set(ENV{PATH} "${msys_bin};$ENV{PATH}")
    set(launch_path "$ENV{PATH}")
    string(REPLACE ";" "\;" launch_path "${launch_path}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CMAKE_COMMAND};-E;env;PATH=${launch_path}")
endif()
# GCC owns compilation, assembly, linking and compiler runtime.
# PSn00bSDK owns platform headers, libraries and disc image tools.
cmake_path(GET ALPHA_PS1_GXX PARENT_PATH alpha_ps1_bin)
cmake_path(GET alpha_ps1_bin PARENT_PATH alpha_ps1_gcc_root)

if(CMAKE_HOST_WIN32)
    set(alpha_ps1_exe ".exe")
else()
    set(alpha_ps1_exe "")
endif()

set(alpha_ps1_triple mipsel-none-elf)

foreach(tool gcc g++)
    if(NOT EXISTS "${alpha_ps1_bin}/${alpha_ps1_triple}-${tool}${alpha_ps1_exe}")
        message(FATAL_ERROR "Missing PS1 GCC driver: ${tool}")
    endif()
endforeach()

set(CMAKE_C_COMPILER
    "${alpha_ps1_bin}/${alpha_ps1_triple}-gcc${alpha_ps1_exe}")
set(CMAKE_CXX_COMPILER "${ALPHA_PS1_GXX}")
set(CMAKE_ASM_COMPILER "${CMAKE_C_COMPILER}")

foreach(tool IN ITEMS AR RANLIB LINKER NM OBJCOPY OBJDUMP STRIP)
    string(TOLOWER "${tool}" name)
    if(tool STREQUAL "LINKER")
        set(name ld)
    endif()
    set(path "${alpha_ps1_bin}/${alpha_ps1_triple}-${name}${alpha_ps1_exe}")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Missing PS1 Binutils component: ${path}")
    endif()
    set(CMAKE_${tool} "${path}")
endforeach()

# PSn00bSDK uses TOOLCHAIN_NM for symbol map generation.
set(TOOLCHAIN_NM "${CMAKE_NM}")
set(CMAKE_SIZE "${alpha_ps1_bin}/${alpha_ps1_triple}-size${alpha_ps1_exe}")

set(alpha_ps1_target_bin
    "${alpha_ps1_gcc_root}/${alpha_ps1_triple}/bin")

foreach(tool as ld)
    if(NOT EXISTS "${alpha_ps1_target_bin}/${tool}${alpha_ps1_exe}")
        message(FATAL_ERROR "Missing GCC target tool: ${tool}")
    endif()
endforeach()

foreach(lang IN ITEMS C CXX ASM)
    string(APPEND CMAKE_${lang}_FLAGS_INIT
        " -B\"${alpha_ps1_target_bin}/\"")
endforeach()

execute_process(
    COMMAND "${CMAKE_CXX_COMPILER}" -print-libgcc-file-name
    OUTPUT_VARIABLE alpha_ps1_libgcc
    OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY)

if(NOT IS_ABSOLUTE "${alpha_ps1_libgcc}" OR
   NOT EXISTS "${alpha_ps1_libgcc}")
    message(FATAL_ERROR "PS1 GCC runtime libgcc is missing")
endif()

file(REAL_PATH "${alpha_ps1_libgcc}" alpha_ps1_libgcc_real)
file(REAL_PATH "${alpha_ps1_gcc_root}" alpha_ps1_gcc_root_real)
cmake_path(IS_PREFIX alpha_ps1_gcc_root_real
    "${alpha_ps1_libgcc_real}" NORMALIZE alpha_ps1_runtime_local)

if(NOT alpha_ps1_runtime_local)
    message(FATAL_ERROR "PS1 libgcc resolved outside selected GCC installation")
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine OUTPUT_VARIABLE alpha_ps1_arch
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpfullversion OUTPUT_VARIABLE alpha_ps1_version
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT alpha_ps1_arch MATCHES "^mipsel(-.*)?-elf$" OR alpha_ps1_version VERSION_LESS 16)
    message(FATAL_ERROR "ALPHA_PS1_GXX requires a MIPS little-endian ELF GCC 16+ cross compiler")
endif()
cmake_path(GET ALPHA_PS1_GXX PARENT_PATH alpha_ps1_bin)
if(EXISTS "${alpha_ps1_gcc_root}/runtime/lib/libstdc++.a")
    set(alpha_ps1_default_stdlib
        "${alpha_ps1_gcc_root}/runtime")
else()
    cmake_path(SET alpha_ps1_default_stdlib NORMALIZE
        "${alpha_ps1_bin}/../../stdlib")
endif()
if(DEFINED ENV{ALPHA_PS1_STDLIB})
    set(alpha_ps1_default_stdlib "$ENV{ALPHA_PS1_STDLIB}")
endif()
set(ALPHA_PS1_STDLIB "${alpha_ps1_default_stdlib}" CACHE PATH "Freestanding libstdc++ for PlayStation")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ALPHA_PS1_STDLIB)
set(alpha_ps1_headers "${ALPHA_PS1_STDLIB}/include/c++/${alpha_ps1_version}")
set(alpha_ps1_stdlibs "")
foreach(library stdc++ supc++)
    set(alpha_ps1_archive "${ALPHA_PS1_STDLIB}/lib/lib${library}.a")
    if(NOT EXISTS "${alpha_ps1_archive}")
        message(FATAL_ERROR "Missing ${alpha_ps1_archive}. Run cmake -P cmake/scripts/BuildPlayStationGCC.cmake or set ALPHA_PS1_STDLIB.")
    endif()
    string(APPEND alpha_ps1_stdlibs " \"${alpha_ps1_archive}\"")
endforeach()
if(NOT EXISTS "${alpha_ps1_headers}/expected" OR NOT EXISTS "${alpha_ps1_headers}/meta"
   OR NOT EXISTS "${alpha_ps1_headers}/fstream"
   OR NOT EXISTS "${alpha_ps1_headers}/filesystem" OR NOT EXISTS "${alpha_ps1_headers}/format"
   OR NOT EXISTS "${alpha_ps1_headers}/${alpha_ps1_arch}/bits/c++config.h")
    message(FATAL_ERROR "Missing target libstdc++ headers at ${alpha_ps1_headers}. Check ALPHA_PS1_STDLIB.")
endif()
set(alpha_ps1_extensions "${CMAKE_CURRENT_LIST_DIR}/platform/stdlib")
if(NOT EXISTS "${alpha_ps1_extensions}/iostream")
    set(alpha_ps1_extensions "${CMAKE_CURRENT_LIST_DIR}/../src/engine/platform/ps1/stdlib")
endif()
set(CMAKE_CXX_COMPILE_OBJECT
    "<CMAKE_CXX_COMPILER> <DEFINES> -I\"${alpha_ps1_extensions}\" -I\"${alpha_ps1_headers}\" -I\"${alpha_ps1_headers}/${alpha_ps1_arch}\" <INCLUDES> <FLAGS> -freflection -fcheck-new -nostdinc++ -o <OBJECT> -c <SOURCE>")
set(CMAKE_CXX_LINK_EXECUTABLE
    "<CMAKE_CXX_COMPILER> <FLAGS> <LINK_FLAGS> <OBJECTS> -o <TARGET> -Wl,--start-group <LINK_LIBRARIES>${alpha_ps1_stdlibs} \"${alpha_ps1_libgcc}\" -Wl,--end-group")
get_property(alpha_ps1_probe GLOBAL PROPERTY IN_TRY_COMPILE)
if(alpha_ps1_probe)
    unset(CMAKE_PROJECT_INCLUDE)
endif()
