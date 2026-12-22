cmake_minimum_required(VERSION 3.28)
include("${CMAKE_CURRENT_LIST_DIR}/../PlayStationSDK.cmake")

if("${ALPHA_PS1_GCC_JOBS}" STREQUAL "")
    include("${CMAKE_CURRENT_LIST_DIR}/../toolchains/BuildContext.cmake")
    alpha_toolchain_build_jobs(ALPHA_PS1_GCC_JOBS)
elseif(NOT ALPHA_PS1_GCC_JOBS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "ALPHA_PS1_GCC_JOBS must be a positive integer")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    include("${CMAKE_CURRENT_LIST_DIR}/WindowsMSYS.cmake")
    alpha_windows_msys(msys UCRT64)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "MSYSTEM=UCRT64"
        "ALPHA_MSYS_PROJECT=${CMAKE_SOURCE_DIR}"
        "ALPHA_MSYS_PS1_SDK=${ps1_root}"
        "ALPHA_MSYS_SCRIPT=${CMAKE_CURRENT_LIST_FILE}"
        "ALPHA_MSYS_JOBS=${ALPHA_PS1_GCC_JOBS}"
        "${msys}/usr/bin/bash.exe" --noprofile --norc -c [=[
            set -eu
            export PATH=/ucrt64/bin:/usr/bin:/bin
            cd "$(cygpath -u "$ALPHA_MSYS_PROJECT")"
            exec /usr/bin/cmake -DALPHA_PS1_SDK="$(cygpath -u "$ALPHA_MSYS_PS1_SDK")" \
                -DALPHA_PS1_GCC_JOBS="$ALPHA_MSYS_JOBS" -P "$(cygpath -u "$ALPHA_MSYS_SCRIPT")"
        ]=] COMMAND_ERROR_IS_FATAL ANY)
    return()
endif()

set(recipes "${CMAKE_CURRENT_LIST_DIR}/../toolchains/GCC/Recipes")
include("${recipes}/PlayStation.cmake")
alpha_ps1_source_config(root)
set(ALPHA_PS1_SDK "${ps1_root}")
if(NOT ALPHA_INSTALL_PREFIX)
    set(ALPHA_INSTALL_PREFIX "${root}/install")
endif()
if(NOT ALPHA_WORK_ROOT)
    set(ALPHA_WORK_ROOT "${root}/work")
endif()
set(ALPHA_BUILD_JOBS "${ALPHA_PS1_GCC_JOBS}")
foreach(component IN ITEMS gcc binutils)
    set(source "${CMAKE_SOURCE_DIR}/external/submodules/others/${component}")
    if(NOT EXISTS "${source}/configure" OR NOT EXISTS "${source}/.git")
        message(FATAL_ERROR "Missing ${component} sources. Run git submodule update --init --recursive.")
    endif()
    string(TOUPPER "${component}" name)
    set(ALPHA_${name}_SOURCE "${source}")
endforeach()
include("${recipes}/BuildPlayStation.cmake")
