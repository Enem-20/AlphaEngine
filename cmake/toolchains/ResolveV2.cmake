include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Identity.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/PrebuiltV2.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/GCC/Recipes/Canadian.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/GCC/Recipes/LinuxPackage.cmake")

set(ALPHA_TOOLCHAIN_V2_LOCK
    "${CMAKE_CURRENT_LIST_DIR}/Toolchains.v2.lock.json"
    CACHE FILEPATH "Toolchain package lock")

include("${CMAKE_CURRENT_LIST_DIR}/CacheLocation.cmake")
alpha_toolchain_default_cache(alpha_v2_default_cache)

set(ALPHA_TOOLCHAIN_V2_CACHE
    "${alpha_v2_default_cache}"
    CACHE PATH "Toolchain installation cache")

set(alpha_default_packages "${CMAKE_SOURCE_DIR}/build/packages/v2-lto")
if(NOT EXISTS "${alpha_default_packages}/Toolchains.v2.lock.json" AND NOT "$ENV{ALPHA_TOOLCHAIN_V2_PACKAGES}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{ALPHA_TOOLCHAIN_V2_PACKAGES}" alpha_default_packages)
endif()
set(ALPHA_TOOLCHAIN_V2_PACKAGES "${alpha_default_packages}"
    CACHE PATH "Local toolchain package directory")

set(alpha_default_url "https://github.com/Enem-20/AlphaEngine/releases/download/toolchains-v2-real192-v1")
if(DEFINED ENV{ALPHA_TOOLCHAIN_V2_URL})
    set(alpha_default_url "$ENV{ALPHA_TOOLCHAIN_V2_URL}")
endif()
set(ALPHA_TOOLCHAIN_V2_URL "${alpha_default_url}" CACHE STRING "HTTPS toolchain repository")

option(ALPHA_TOOLCHAIN_AUTO_ACQUIRE "Acquire missing toolchains" ON)
option(ALPHA_TOOLCHAIN_ALLOW_SOURCE "Allow building toolchains from local sources" ON)
option(ALPHA_TOOLCHAIN_OFFLINE "Do not acquire remote toolchain dependencies" OFF)
option(ALPHA_TOOLCHAIN_V2_OFFLINE "Disable remote package downloads" OFF)

function(alpha_resolve_toolchain_v2 out target)
    set(${out} "" PARENT_SCOPE)

    if(NOT target MATCHES "^[a-z0-9_-]+$")
        message(FATAL_ERROR "Invalid target ID: ${target}")
    endif()

    alpha_toolchain_host_identity(
        host_os host_arch host_abi)

    string(TOLOWER "${host_os}" host_os)

    if(host_os STREQUAL "darwin")
        set(host "macos-${host_arch}")
    else()
        set(host "${host_os}-${host_arch}")
    endif()

    if(NOT EXISTS "${ALPHA_TOOLCHAIN_V2_LOCK}")
        message(STATUS "Toolchain v2 lock unavailable")
        return()
    endif()

    file(READ "${ALPHA_TOOLCHAIN_V2_LOCK}" lock)

    string(JSON schema GET "${lock}" schema)

    if(NOT schema STREQUAL "2")
        message(FATAL_ERROR "Unsupported toolchain lock schema")
    endif()

    string(JSON package ERROR_VARIABLE error
        GET "${lock}" packages "${host}" "${target}")

    if(NOT error STREQUAL "NOTFOUND")
        message(STATUS
            "No prebuilt package for ${host}/${target}")
        return()
    endif()

    string(JSON archive GET "${package}" archive)
    string(JSON digest GET "${package}" sha256)
    string(JSON manifest GET "${package}" manifest)

    if(host_os STREQUAL "windows")
        set(recipe GNU_CANADIAN)
    elseif(host_os STREQUAL "linux")
        set(recipe GNU_LINUX_PACKAGE)
    else()
        message(STATUS "Unsupported HOST: ${host_os}")
        return()
    endif()

    set(directory
        "${ALPHA_TOOLCHAIN_V2_CACHE}/manifests")

    file(MAKE_DIRECTORY "${directory}")

    string(SHA256 manifest_id "${manifest}")

    set(manifest_path
        "${directory}/${manifest_id}.json")

    file(LOCK "${manifest_path}.lock"
        GUARD FUNCTION
        TIMEOUT 600)

    file(WRITE "${manifest_path}.tmp" "${manifest}\n")

    file(RENAME
        "${manifest_path}.tmp"
        "${manifest_path}")

    set(options)

    if(ALPHA_TOOLCHAIN_V2_OFFLINE OR ALPHA_TOOLCHAIN_OFFLINE OR NOT ALPHA_TOOLCHAIN_AUTO_ACQUIRE)
        list(APPEND options OFFLINE)
    endif()

    set(remote_args)

    if(ALPHA_TOOLCHAIN_V2_URL)
        list(APPEND remote_args
            BASE_URL "${ALPHA_TOOLCHAIN_V2_URL}")
    endif()

    alpha_resolve_prebuilt_v2(root
        CACHE_ROOT "${ALPHA_TOOLCHAIN_V2_CACHE}"
        PACKAGE_DIR "${ALPHA_TOOLCHAIN_V2_PACKAGES}"
        ARCHIVE "${archive}"
        SHA256 "${digest}"
        MANIFEST "${manifest_path}"
        RECIPE "${recipe}"
        ${remote_args}
        ${options}
    )

    if(root)
        message(STATUS
            "Resolved toolchain: ${host}/${target}")

        message(STATUS "Toolchain root: ${root}")
    endif()

    set(${out} "${root}" PARENT_SCOPE)
endfunction()
