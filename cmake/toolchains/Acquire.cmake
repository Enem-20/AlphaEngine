include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/ResolveV2.cmake")

option(
    ALPHA_USE_PREBUILT_TOOLCHAINS
    "Prefer prebuilt AlphaEngine toolchains"
    ON
)

function(alpha_acquire_prebuilt_toolchain out target)
    set(${out} "" PARENT_SCOPE)

    if(NOT ALPHA_USE_PREBUILT_TOOLCHAINS)
        return()
    endif()

    alpha_resolve_toolchain_v2(root "${target}")

    if(NOT root)
        return()
    endif()

    if(NOT IS_DIRECTORY "${root}/bin")
        message(FATAL_ERROR
            "Invalid toolchain installation: ${root}")
    endif()

    set(${out} "${root}" PARENT_SCOPE)
endfunction()

function(alpha_get_prebuilt_drivers root out_c out_cxx)
    set(manifest "${root}/manifest.json")

    alpha_manifest_get(triple "${manifest}" target triple)
    alpha_manifest_get(host "${manifest}" host os)

    set(suffix "")

    if(host STREQUAL "Windows")
        set(suffix ".exe")
    endif()

    foreach(driver IN ITEMS gcc g++)
        set(path "${root}/bin/${triple}-${driver}${suffix}")

        if(NOT EXISTS "${path}")
            set(path "${root}/bin/${driver}${suffix}")
        endif()

        if(NOT EXISTS "${path}")
            message(FATAL_ERROR
                "Missing GCC driver: ${driver}")
        endif()

        if(driver STREQUAL "gcc")
            set(${out_c} "${path}" PARENT_SCOPE)
        else()
            set(${out_cxx} "${path}" PARENT_SCOPE)
        endif()
    endforeach()
endfunction()
