include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../../Lifecycle.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../sources/Acquire.cmake")

# Import a complete GNU cross SDK or invoke an external build recipe.
# The builder owns target libc/bootstrap and must install into the final prefix.
function(alpha_install_gnu_cross prefix)
    if(ALPHA_SOURCE_LOCK AND NOT ALPHA_GNU_CROSS_BUILDER)
        set(required GCC BINUTILS)
        if(T_TRIPLE MATCHES "-w64-mingw32$")
            list(APPEND required MINGW)
        elseif(T_TRIPLE MATCHES "-linux-gnu[A-Za-z0-9_]*$" AND NOT ALPHA_TARGET_SYSROOT)
            list(APPEND required LINUX GLIBC)
        endif()
        foreach(component IN LISTS required)
            if(NOT ALPHA_${component}_SOURCE)
                alpha_acquire_source(ALPHA_${component}_SOURCE "${component}" "${ALPHA_SOURCE_LOCK}" "${ALPHA_SOURCE_CACHE}")
            endif()
        endforeach()
    endif()
    if(NOT ALPHA_GNU_CROSS_BUILDER AND ALPHA_GCC_SOURCE AND ALPHA_BINUTILS_SOURCE)
        if(T_TRIPLE MATCHES "-w64-mingw32$")
            set(ALPHA_GNU_CROSS_BUILDER "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildMinGW.cmake")
        elseif(T_TRIPLE MATCHES "-linux-gnu[A-Za-z0-9_]*$" AND NOT ALPHA_TARGET_SYSROOT AND ALPHA_LINUX_SOURCE AND ALPHA_GLIBC_SOURCE)
            set(ALPHA_GNU_CROSS_BUILDER "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildLinuxToolchain.cmake")
        else()
            set(ALPHA_GNU_CROSS_BUILDER "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BuildHosted.cmake")
        endif()
    endif()
    if(NOT IS_ABSOLUTE "${ALPHA_GNU_CROSS_BUILDER}" OR NOT EXISTS "${ALPHA_GNU_CROSS_BUILDER}")
        message(FATAL_ERROR "Set ALPHA_GNU_CROSS_BUILDER to a CMake script, or import a complete cross SDK")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}"
        "-DALPHA_INSTALL_PREFIX=${prefix}" "-DALPHA_TARGET_TRIPLE=${T_TRIPLE}"
        "-DALPHA_GCC_VERSION=${T_VERSION}" "-DALPHA_TARGET_ABI=${T_ABI}"
        "-DALPHA_SYSROOT_ID=${T_SYSROOT_ID}"
        "-DALPHA_GCC_SOURCE=${ALPHA_GCC_SOURCE}"
        "-DALPHA_BINUTILS_SOURCE=${ALPHA_BINUTILS_SOURCE}"
        "-DALPHA_MINGW_SOURCE=${ALPHA_MINGW_SOURCE}"
        "-DALPHA_TARGET_SYSROOT=${ALPHA_TARGET_SYSROOT}"
        "-DALPHA_LINUX_SOURCE=${ALPHA_LINUX_SOURCE}"
        "-DALPHA_GLIBC_SOURCE=${ALPHA_GLIBC_SOURCE}"
        "-DALPHA_KERNEL_ARCH=${ALPHA_KERNEL_ARCH}"
        "-DALPHA_GCC_SOURCE_ID=${ALPHA_GCC_SOURCE_ID}"
        "-DALPHA_BINUTILS_SOURCE_ID=${ALPHA_BINUTILS_SOURCE_ID}"
        "-DALPHA_LINUX_SOURCE_ID=${ALPHA_LINUX_SOURCE_ID}"
        "-DALPHA_GLIBC_SOURCE_ID=${ALPHA_GLIBC_SOURCE_ID}"
        "-DALPHA_BUILD_JOBS=${ALPHA_BUILD_JOBS}" -P "${ALPHA_GNU_CROSS_BUILDER}"
        COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(alpha_validate_gnu_cross prefix out)
    set(${out} FALSE PARENT_SCOPE)
    set(suffix "")
    if(CMAKE_HOST_WIN32)
        set(suffix ".exe")
    endif()
    foreach(driver IN ITEMS gcc g++)
        set(exe "${prefix}/bin/${T_TRIPLE}-${driver}${suffix}")
        if(NOT EXISTS "${exe}" OR IS_DIRECTORY "${exe}")
            return()
        endif()
        execute_process(COMMAND "${exe}" -dumpmachine RESULT_VARIABLE status OUTPUT_VARIABLE triple OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT status STREQUAL "0" OR NOT triple STREQUAL T_TRIPLE)
            return()
        endif()
        execute_process(COMMAND "${exe}" -dumpfullversion RESULT_VARIABLE status OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT status STREQUAL "0" OR NOT version VERSION_EQUAL T_VERSION)
            return()
        endif()
    endforeach()
    # Link a hosted C++ program without running target code on the host.
    string(RANDOM LENGTH 16 token)
    set(probe "${CMAKE_CURRENT_BINARY_DIR}/alpha-cross-probe-${token}")
    file(MAKE_DIRECTORY "${probe}")
    file(WRITE "${probe}/main.cpp" "#include <iostream>\nint main(){std::cout << 42;}\n")
    execute_process(COMMAND "${exe}" "${probe}/main.cpp" -o "${probe}/program" RESULT_VARIABLE status OUTPUT_QUIET ERROR_QUIET)
    file(REMOVE_RECURSE "${probe}")
    if(status STREQUAL "0")
        set(${out} TRUE PARENT_SCOPE)
    endif()
endfunction()
alpha_register_toolchain_recipe(NAME GNU_CROSS PROVIDER GCC INSTALL alpha_install_gnu_cross VALIDATE alpha_validate_gnu_cross)
