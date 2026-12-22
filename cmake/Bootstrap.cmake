include_guard(GLOBAL)
if(CMAKE_VERSION VERSION_LESS 3.30 AND NOT CMAKE_USER_MAKE_RULES_OVERRIDE_CXX)
    # Also provide the dialect flags to nested compiler ABI probes.
    set(CMAKE_USER_MAKE_RULES_OVERRIDE_CXX "${CMAKE_CURRENT_LIST_DIR}/GNUStandard.cmake")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/ToolchainSetup.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/toolchains/Acquire.cmake")

# Initialize only missing checkouts. A local branch, changed HEAD or work
# in an already initialized submodule must survive a preset invocation.
function(alpha_initialize_submodules)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/.git" OR NOT EXISTS "${CMAKE_SOURCE_DIR}/.gitmodules"
       OR ALPHA_TOOLCHAIN_OFFLINE OR NOT ALPHA_TOOLCHAIN_AUTO_ACQUIRE)
        return()
    endif()
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" config --file .gitmodules --get-regexp "^submodule[.].*[.]path$"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE entries
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    string(REPLACE "\n" ";" entries "${entries}")
    set(missing)
    foreach(entry IN LISTS entries)
        string(REGEX REPLACE "^submodule[.].*[.]path " "" path "${entry}")
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${path}/.git")
            list(APPEND missing "${path}")
        endif()
    endforeach()
    if(missing)
        file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/build")
        file(LOCK "${CMAKE_SOURCE_DIR}/build/submodules.lock" GUARD FUNCTION TIMEOUT 3600)
        set(pending)
        foreach(path IN LISTS missing)
            if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${path}/.git")
                list(APPEND pending "${path}")
            endif()
        endforeach()
        if(pending)
            # .gitmodules shallow=true applies to the initial clone. A second
            # fetch for a pinned commit outside that tip also needs --depth.
            message(STATUS "Initializing submodules: ${pending}")
            execute_process(COMMAND "${GIT_EXECUTABLE}" submodule update --init --recursive
                --depth=1 --jobs=3 -- ${pending}
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" COMMAND_ERROR_IS_FATAL ANY)
        endif()
    endif()
endfunction()

# Ninja must exist before the first project(), including LANGUAGES NONE.
function(alpha_prepare_ubuntu_host)
    if(ALPHA_REFRESH_PRESETS)
        alpha_apt_dependencies(ninja-build)
        return()
    endif()
    set(packages ca-certificates git ninja-build libstdc++6 libzstd1)
    if(NOT ALPHA_PLATFORM STREQUAL "PS1" AND NOT ALPHA_GROUP AND NOT ALPHA_PROJECT_ALL)
        list(APPEND packages build-essential pkg-config)
        if(NOT ALPHA_TARGET STREQUAL "windows" AND NOT ALPHA_PROFILE STREQUAL "Embedded"
           AND (NOT DEFINED ALPHA_BUILD_RENDERER OR ALPHA_BUILD_RENDERER OR ALPHA_BUILD_AUDIO_PLAYBACK))
            list(APPEND packages
                libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev
                libxss-dev libxtst-dev libxrender-dev libxinerama-dev libxxf86vm-dev
                libwayland-dev libwayland-bin libxkbcommon-dev wayland-protocols libdecor-0-dev
                libgl-dev libglx-dev libegl-dev libgles-dev libdrm-dev libgbm-dev libvulkan1
                libasound2-dev libpulse-dev libudev-dev libdbus-1-dev libpipewire-0.3-dev)
        endif()
    endif()
    alpha_apt_dependencies(${packages})
endfunction()

function(alpha_prepare_gnu_build_host)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        alpha_linux_dependencies()
    endif()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/BootstrapArgs.cmake")

function(alpha_prepare_demo_sdk)
    if(EXISTS "${ALPHA_DEMO_SDK}/lib/cmake/AlphaEngine/AlphaEngineConfig.cmake")
        return()
    endif()
    foreach(preset IN ITEMS sdk sdk-release)
        if(ALPHA_DEMO_SDK STREQUAL "${CMAKE_SOURCE_DIR}/build/engine-${preset}/install")
            message(STATUS "Building missing demo SDK with preset ${preset}")
            alpha_bootstrap_args(args)
            execute_process(COMMAND "${CMAKE_COMMAND}" --preset "${preset}" ${args}
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" COMMAND_ERROR_IS_FATAL ANY)
            execute_process(COMMAND "${CMAKE_COMMAND}" --build --preset "${preset}"
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" COMMAND_ERROR_IS_FATAL ANY)
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "Missing SDK at ALPHA_DEMO_SDK=${ALPHA_DEMO_SDK}")
endfunction()

if(CMAKE_HOST_WIN32)
    include("${CMAKE_CURRENT_LIST_DIR}/host-tools/Windows.cmake")
    alpha_prepare_windows_host()
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND EXISTS "/etc/os-release")
    cmake_host_system_information(RESULT alpha_distro QUERY DISTRIB_ID)
    if(alpha_distro STREQUAL "ubuntu")
        alpha_prepare_ubuntu_host()
    endif()
endif()
if(NOT ALPHA_REFRESH_PRESETS)
    alpha_initialize_submodules()
endif()
