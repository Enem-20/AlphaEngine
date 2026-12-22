include_guard(GLOBAL)
alpha_project_support(PROVIDER GCC TARGETS ps1-mipsel HOSTS linux-x86_64 windows-x86_64)

macro(alpha_ps1_project_toolchain id)
    set(ALPHA_PS1_GXX
        "${alpha_managed_cxx}"
        CACHE FILEPATH "PS1 compiler" FORCE)

    set(ALPHA_PS1_STDLIB
        "${alpha_managed_root}/runtime"
        CACHE PATH "PS1 freestanding STL" FORCE)

    set(ALPHA_BUILD_PS1_GCC OFF CACHE BOOL "" FORCE)

    if(NOT EXISTS "${ALPHA_PS1_STDLIB}/lib/libstdc++.a")
        message(FATAL_ERROR "Incomplete PS1 runtime")
    endif()

    # This branch runs as CMAKE_PROJECT_INCLUDE_BEFORE, before project()
    # initializes the PS1 compiler. PlayStation selects the actual toolchain.
    if(NOT AlphaEngine_DIR OR NOT EXISTS "${AlphaEngine_DIR}/PlayStation.cmake")
        message(FATAL_ERROR "Select a PS1 SDK with AlphaEngine_DIR")
    endif()
    include("${AlphaEngine_DIR}/PlayStation.cmake")
    list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ALPHA_PS1_GXX ALPHA_PS1_STDLIB ALPHA_PS1_SDK ALPHA_PS1_ROOT)
endmacro()

macro(alpha_ps1_project_preset id)
    set(toolchain "")
    set(platform_cache [=["CMAKE_PROJECT_INCLUDE_BEFORE":"${sourceDir}/cmake/ManagedToolchain.cmake",
        "ALPHA_PS1_SDK":"${sourceDir}/external/preloaded/toolchains/ps1/sdk","ALPHA_PS1_CXX26":true,
        "ALPHA_BUILD_PS1_GCC":false,"ALPHA_FETCH_PS1_SDK":false,"BUILD_TESTING":true,]=])
    set(build_targets ",\"targets\":[\"${GAME_NAME}Disc\"]")
    set(run_tests ON)
endmacro()

macro(alpha_ps1_project_inputs id)
    set(ALPHA_DEFER_PS1_SOURCE "${ALPHA_TOOLCHAIN_ALLOW_SOURCE}")
    if(reuse AND NOT ALPHA_PS1_SDK AND EXISTS "${staging}/ps1-sdk/lib/libpsn00b/cmake/libpsn00b-release.cmake")
        set(ALPHA_PS1_SDK "${staging}/ps1-sdk")
    endif()
    include("${engine}/cmake/PlayStationSDK.cmake")
    if(NOT ps1_root)
        list(APPEND missing_inputs "sdk/${id}")
        set(ps1_root "${staging}/ps1-sdk")
    endif()
    set(ALPHA_CONFIGURED_PS1_SDK "${ps1_root}")
    set(ALPHA_PS1_SDK "${ps1_root}")
endmacro()

macro(alpha_ps1_project_check id)
    if(NOT ALPHA_CONFIGURED_PS1_SDK)
        if(CMAKE_HOST_WIN32)
            set(ALPHA_CONFIGURED_PS1_SDK "${ALPHA_CONFIGURED_SDK_ROOT}/tools/ps1/PSn00bSDK-0.24-win32")
        else()
            set(ALPHA_CONFIGURED_PS1_SDK "${ALPHA_CONFIGURED_SDK_ROOT}/tools/ps1/PSn00bSDK-0.24-Linux")
        endif()
    endif()
    require_file("${ALPHA_CONFIGURED_PS1_SDK}/lib/libpsn00b/cmake/sdk.cmake")
endmacro()

macro(alpha_ps1_project_validate_sdk id)
    require_file("${dir}/scripts/ps1_image.cmake")
endmacro()

macro(alpha_ps1_project_copy_sdk id)
    file(COPY "${modules}/PlayStation.cmake" "${modules}/PlayStationGCC.cmake"
        "${modules}/PlayStationSDK.cmake" "${modules}/PlayStationOptimization.cmake" DESTINATION "${dir}")
endmacro()

macro(alpha_ps1_project_stage id)
    set(ps1 "${preloaded}/toolchains/ps1/sdk")
    file(COPY "${ALPHA_CONFIGURED_PS1_SDK}/lib/libpsn00b" DESTINATION "${ps1}/lib")
    if(IS_DIRECTORY "${ALPHA_CONFIGURED_PS1_SDK}/include")
        file(COPY "${ALPHA_CONFIGURED_PS1_SDK}/include" DESTINATION "${ps1}")
    endif()
    file(GLOB notices "${ALPHA_CONFIGURED_PS1_SDK}/LICENSE*" "${ALPHA_CONFIGURED_PS1_SDK}/COPYING*" "${ALPHA_CONFIGURED_PS1_SDK}/README*")
    file(COPY ${notices} DESTINATION "${ps1}")
endmacro()

macro(alpha_ps1_project_prepare_source id)
    include("${modules}/host-tools/recipes/PlayStation.cmake")
    set(ps "${work}/downloads/PSn00bSDK")
    alpha_ps1_checkout("${ps}")
    set(ps1_root "${work}/ps1-headers")
    file(COPY "${ps}/libpsn00b/include/" DESTINATION "${ps1_root}/include/libpsn00b")
endmacro()

macro(alpha_ps1_project_compiler id)
    alpha_target_get("${id}" TRIPLE triple)
    run_recipe("${name}" "${recipes}/BuildPlayStation.cmake" ${common} "-DALPHA_INSTALL_PREFIX=${root}"
        "-DALPHA_TARGET_TRIPLE=${triple}"
        "-DALPHA_WORK_ROOT=${work}/${name}/build" "-DALPHA_PS1_SDK=${ps1_root}")
endmacro()

macro(alpha_ps1_project_build_sdk id)
    alpha_portable_ps1_sdk("${ps}" "${work}/${machine}-${id}/install"
        "${work}/ps1-sdk" "${staging}/ps1-sdk" "${jobs}")
endmacro()

macro(alpha_ps1_project_canadian id)
    list(APPEND args "-DALPHA_PS1_STDLIB=${input}/runtime" "-DALPHA_PS1_SDK=${ps1_root}")
endmacro()
