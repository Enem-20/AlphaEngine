include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/GccHeaders.cmake")

# Call in a dedicated game directory after project(). CMake still obtains
# its Android ABI, CRT, linker driver and libc++ from the NDK. Pass C after
# the prefix for projects that also compile C sources (e.g. the Lua VM).
# Do not use Clang PCH, modules or bitcode with this rule.
function(alpha_android_gcc prefix)
    if(NOT ANDROID OR NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The Android GCC build currently needs a Linux host and the NDK toolchain")
    endif()
    # CMake sees the NDK Clang driver, so the regular GNU optimization
    # functions do not apply. Keep AUTO on the project's existing flags.
    set(ALPHA_ANDROID_OPTIMIZATION AUTO CACHE STRING "Android GCC release optimization")
    set_property(CACHE ALPHA_ANDROID_OPTIMIZATION PROPERTY STRINGS AUTO BALANCED SPEED SIZE)
    set(opt "")
    if(ALPHA_ANDROID_OPTIMIZATION STREQUAL "BALANCED")
        set(opt -O2)
    elseif(ALPHA_ANDROID_OPTIMIZATION STREQUAL "SPEED")
        set(opt -O3)
    elseif(ALPHA_ANDROID_OPTIMIZATION STREQUAL "SIZE")
        set(opt -Os)
    elseif(NOT ALPHA_ANDROID_OPTIMIZATION STREQUAL "AUTO")
        message(FATAL_ERROR "Invalid ALPHA_ANDROID_OPTIMIZATION: ${ALPHA_ANDROID_OPTIMIZATION}")
    endif()
    if(opt)
        add_compile_options("$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:${opt}>")
    endif()
    if(ANDROID_ABI STREQUAL "arm64-v8a")
        set(triple aarch64-linux-android)
        set(machine "-ffixed-x18 -mno-outline-atomics")
    elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
        set(triple arm-linux-androideabi)
        set(machine "-march=armv7-a -mthumb -mfloat-abi=softfp -mfpu=neon")
    else()
        message(FATAL_ERROR "Unsupported GCC ABI: ${ANDROID_ABI}")
    endif()
    set(gxx "${prefix}/bin/${triple}-g++")
    execute_process(COMMAND "${gxx}" -dumpfullversion OUTPUT_VARIABLE version
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT version MATCHES "^16[.]2([.]|$)")
        message(FATAL_ERROR "Expected GCC 16.2, got ${version}")
    endif()
    execute_process(COMMAND "${gxx}" -print-file-name=include OUTPUT_VARIABLE builtin
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(sysroot "${CMAKE_SYSROOT}")
    set(api "${ANDROID_PLATFORM_LEVEL}")
    if(NOT api)
        set(api "${CMAKE_SYSTEM_VERSION}")
    endif()
    if(NOT EXISTS "${sysroot}/usr/include/${triple}/asm" OR NOT api MATCHES "^[0-9]+$" OR api LESS 21)
        message(FATAL_ERROR "Invalid Android sysroot or API ${sysroot} ${api}")
    endif()
    set(compat "${CMAKE_CURRENT_BINARY_DIR}/gcc-ndk")
    alpha_android_gcc_headers("${sysroot}" "${compat}")
    alpha_android_gcc_meta_headers("${sysroot}" "${compat}" "${prefix}/include/alpha-gcc/meta")
    set(headers "${sysroot}/usr/include")
    # Bionic FORTIFY declares Clang-only overloadable functions. Retain the
    # NDK stack protector and use GNU's own object size diagnostics.
    string(CONCAT common
        "--sysroot=\"${sysroot}\" ${machine} -Wno-attributes -U_FORTIFY_SOURCE "
        "-D__ANDROID__=1 -D__ANDROID_API__=${api} -D__ANDROID_MIN_SDK_VERSION__=${api} "
        "-nostdinc -include \"${compat}/Bionic.hpp\"")
    string(CONCAT system_headers
        "-isystem \"${compat}/bionic\" -isystem \"${headers}/${triple}\" "
        "-isystem \"${builtin}\" -isystem \"${headers}\"")
    string(CONCAT options "${common} -std=gnu++26 -freflection -fno-gnu-unique -nostdinc++ "
        "-isystem \"${compat}/meta\" -isystem \"${compat}/libcxx\" -isystem \"${headers}/c++/v1\" ${system_headers}")
    # The NDK injects a Clang-only option in Debug. Keep -g and user flags.
    foreach(language IN ITEMS CXX ${ARGN})
        string(REPLACE "-fno-limit-debug-info" "" debug_flags "${CMAKE_${language}_FLAGS_DEBUG}")
        set(CMAKE_${language}_FLAGS_DEBUG "${debug_flags}" PARENT_SCOPE)
    endforeach()
    set(CMAKE_CXX_COMPILE_OBJECT
        "\"${gxx}\" <DEFINES> <INCLUDES> <FLAGS> ${options} -o <OBJECT> -c <SOURCE>" PARENT_SCOPE)
    if("C" IN_LIST ARGN)
        set(gcc "${prefix}/bin/${triple}-gcc")
        if(NOT CMAKE_C_COMPILER_LOADED OR NOT EXISTS "${gcc}")
            message(FATAL_ERROR "Android GCC C sources require project(... LANGUAGES C CXX) and ${gcc}")
        endif()
        set(CMAKE_C_COMPILE_OBJECT
            "\"${gcc}\" <DEFINES> <INCLUDES> <FLAGS> ${common} ${system_headers} -o <OBJECT> -c <SOURCE>" PARENT_SCOPE)
        # External C builds (LuaJIT) need the same Bionic overlay and ABI flags.
        set(ALPHA_ANDROID_GCC_C "${gcc}" PARENT_SCOPE)
        if(CMAKE_BUILD_TYPE STREQUAL "Release" AND opt)
            string(APPEND common " ${opt}")
        endif()
        set(ALPHA_ANDROID_GCC_CFLAGS "${common} ${system_headers}" PARENT_SCOPE)
    endif()
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF PARENT_SCOPE)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF PARENT_SCOPE)
    message(STATUS "Android C++ compiler GCC ${version} for ${triple}, API ${api}. Linker from NDK")
endfunction()
