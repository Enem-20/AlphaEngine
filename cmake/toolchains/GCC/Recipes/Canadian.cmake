include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/../../Lifecycle.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Canadian/Validate.cmake")

function(alpha_install_gnu_canadian prefix)
    if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR
            "Canadian source build requires Linux BUILD")
    endif()

    if(DEFINED T_LTO)
        set(ALPHA_CANADIAN_LTO "${T_LTO}")
    endif()

    if(DEFINED T_THREADS)
        set(ALPHA_TARGET_THREADS "${T_THREADS}")
    endif()

    set(args
        "-DALPHA_INSTALL_PREFIX=${prefix}"
        "-DALPHA_TARGET_TRIPLE=${T_TRIPLE}"
        "-DALPHA_GCC_VERSION=${T_VERSION}"
        "-DALPHA_TARGET_ABI=${T_ABI}"
        "-DALPHA_BUILD_TRIPLE=${T_BUILD_TRIPLE}"
        "-DALPHA_HOST_TRIPLE=x86_64-w64-mingw32"
    )

    foreach(field IN ITEMS
        BUILD_ROOT
        HOST_ROOT
        TARGET_ROOT
        TARGET_TOOLS
        HOST_DEPS
        GCC_SOURCE
        GCC_SOURCE_ID
        BINUTILS_SOURCE
        BINUTILS_SOURCE_ID
        TARGET_THREADS
    )
        if(NOT ALPHA_${field})
            message(FATAL_ERROR "Required: ALPHA_${field}")
        endif()

        list(APPEND args
            "-DALPHA_${field}=${ALPHA_${field}}")
    endforeach()

    foreach(field IN ITEMS
        TARGET_SYSROOT
        PS1_STDLIB
        PS1_SDK
        GMP_SOURCE
        MPFR_SOURCE
        MPC_SOURCE
        ZSTD_SOURCE
        ZSTD_SOURCE_ID
        BUILD_JOBS
        CANADIAN_LTO
    )
        if(DEFINED ALPHA_${field})
            list(APPEND args
                "-DALPHA_${field}=${ALPHA_${field}}")
        endif()
    endforeach()

    list(APPEND args
        "-DALPHA_WORK_ROOT=${prefix}.canadian-build")

    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            ${args}
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Canadian/Build.cmake"
        COMMAND_ERROR_IS_FATAL ANY
    )
endfunction()

alpha_register_toolchain_recipe(
    NAME GNU_CANADIAN
    PROVIDER GCC
    INSTALL alpha_install_gnu_canadian
    VALIDATE alpha_validate_gnu_canadian
)
