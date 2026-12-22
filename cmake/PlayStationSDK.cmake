set(ALPHA_PS1_SDK "$ENV{ALPHA_PS1_SDK}" CACHE PATH "PSn00bSDK installation prefix")
option(ALPHA_FETCH_PS1_SDK "Download the PlayStation toolchain on first use" ON)
if(ALPHA_PS1_SDK)
    set(ps1_root "${ALPHA_PS1_SDK}")
elseif(DEFINED ENV{PSN00BSDK_LIBS} AND NOT "$ENV{PSN00BSDK_LIBS}" STREQUAL "")
    cmake_path(SET ps1_root NORMALIZE "$ENV{PSN00BSDK_LIBS}/../..")
else()
    set(tools "${CMAKE_SOURCE_DIR}/build/tools/ps1")
    if(CMAKE_HOST_WIN32)
        set(package "PSn00bSDK-0.24-win32")
        set(hash "13a355afa89ecb2505882388841c42d9d231d40bbbe9ae22eb5e16abe19b2ea7")
    else()
        set(package "PSn00bSDK-0.24-Linux")
        set(hash "5ada7c9478d795b22bde96ee23d6869290c14a740bcde3d57c01c342a26ded35")
    endif()
    set(ps1_root "${tools}/${package}")
    function(alpha_prepare_ps1_sdk)
        file(MAKE_DIRECTORY "${tools}")
        file(LOCK "${tools}/setup.lock" GUARD FUNCTION TIMEOUT 1800)
        if(CMAKE_HOST_WIN32)
            set(suffix .exe)
        endif()
        if(EXISTS "${ps1_root}/lib/libpsn00b/cmake/sdk.cmake"
           AND EXISTS "${ps1_root}/bin/elf2x${suffix}"
           AND EXISTS "${ps1_root}/bin/mkpsxiso${suffix}")
            return()
        endif()

        set(archive "${ps1_root}.zip")
        if(NOT EXISTS "${archive}" AND ALPHA_TOOLCHAIN_V2_PACKAGES)
            include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/toolchains/CacheLocation.cmake")
            alpha_archive_path(local_sdk "${ALPHA_TOOLCHAIN_V2_PACKAGES}" "${ALPHA_TOOLCHAIN_V2_CACHE}" "${package}.zip")
            if(EXISTS "${local_sdk}")
                file(COPY_FILE "${local_sdk}" "${archive}")
            endif()
        endif()
        if(EXISTS "${archive}")
            file(SHA256 "${archive}" local_hash)
        endif()
        if(NOT local_hash STREQUAL hash)
            if(ALPHA_TOOLCHAIN_OFFLINE OR NOT ALPHA_FETCH_PS1_SDK
               OR (DEFINED ALPHA_TOOLCHAIN_AUTO_ACQUIRE AND NOT ALPHA_TOOLCHAIN_AUTO_ACQUIRE))
                message(FATAL_ERROR "Missing PSn00bSDK. Set ALPHA_PS1_SDK or provide the verified archive at ${archive}.")
            endif()
            file(DOWNLOAD "https://github.com/Lameguy64/PSn00bSDK/releases/download/v0.24/${package}.zip"
                "${archive}.part" STATUS status TLS_VERIFY ON INACTIVITY_TIMEOUT 60 SHOW_PROGRESS)
            list(GET status 0 code)
            if(NOT code EQUAL 0)
                file(REMOVE "${archive}.part")
                if(ALPHA_DEFER_PS1_SOURCE)
                    set(ps1_root "" PARENT_SCOPE)
                    return()
                endif()
                message(FATAL_ERROR "PSn00bSDK download failed: ${status}")
            endif()
            file(SHA256 "${archive}.part" actual)
            if(NOT actual STREQUAL hash)
                file(REMOVE "${archive}.part")
                message(FATAL_ERROR "PSn00bSDK checksum mismatch")
            endif()
            file(RENAME "${archive}.part" "${archive}")
        endif()
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${tools}")
    endfunction()
    cmake_host_system_information(RESULT arch QUERY OS_PLATFORM)
    if(NOT (CMAKE_HOST_LINUX OR CMAKE_HOST_WIN32) OR NOT arch MATCHES "^(x86_64|amd64|AMD64|x64)$")
        message(FATAL_ERROR "Set ALPHA_PS1_SDK to a local PSn00bSDK installation on this host")
    endif()
    alpha_prepare_ps1_sdk()
endif()

# AlphaEngine independent PS1 host tools

set(ALPHA_HOST_TOOLS_DIR "$ENV{ALPHA_HOST_TOOLS_DIR}"
    CACHE PATH "Root directory containing AlphaEngine host packages")

if(ALPHA_HOST_TOOLS_DIR)
    include("${CMAKE_CURRENT_LIST_DIR}/host-tools/SelectHost.cmake")

    alpha_host_executable(alpha_elf2x
        "${ALPHA_HOST_TOOLS_DIR}" elf2x)

    alpha_host_executable(alpha_mkpsxiso
        "${ALPHA_HOST_TOOLS_DIR}" mkpsxiso)

    set(ELF2X "${alpha_elf2x}"
        CACHE FILEPATH "Selected PS1 executable converter" FORCE)

    set(MKPSXISO "${alpha_mkpsxiso}"
        CACHE FILEPATH "Selected PS1 disc image builder" FORCE)

    list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
        ALPHA_HOST_TOOLS_DIR ELF2X MKPSXISO)

    message(STATUS "PS1 host elf2x: ${ELF2X}")
    message(STATUS "PS1 host mkpsxiso: ${MKPSXISO}")
endif()
