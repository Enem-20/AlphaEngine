include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/PackageV2.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CacheLocation.cmake")

function(alpha_download_package_v2 url path result)
    file(DOWNLOAD "${url}" "${path}" TLS_VERIFY ON
        INACTIVITY_TIMEOUT 120 SHOW_PROGRESS STATUS status)
    set(${result} "${status}" PARENT_SCOPE)
endfunction()

function(alpha_check_archive_id filename digest)
    if(NOT filename MATCHES "^[A-Za-z0-9_-][A-Za-z0-9_.-]*[.]tar[.]gz$")
        message(FATAL_ERROR "Invalid package filename")
    endif()

    string(LENGTH "${digest}" length)

    if(NOT length EQUAL 64 OR
       NOT digest MATCHES "^[0-9a-fA-F]+$")
        message(FATAL_ERROR "Invalid package SHA256")
    endif()
endfunction()

# Fetch without importing. A portable project also needs archives for other hosts.
function(alpha_fetch_archive_v2 out directory cache filename digest url offline)
    set(${out} "" PARENT_SCOPE)
    alpha_check_archive_id("${filename}" "${digest}")
    string(TOLOWER "${digest}" expected_hash)
    alpha_archive_path(archive "${directory}" "${cache}" "${filename}")

    if(NOT EXISTS "${archive}")
        if(offline OR NOT url)
            message(STATUS
                "Prebuilt package unavailable: ${filename}")
            return()
        endif()

        if(NOT url MATCHES "^https://")
            message(FATAL_ERROR
                "Package repository must use HTTPS")
        endif()

        file(MAKE_DIRECTORY "${directory}")
        file(LOCK "${archive}.lock" GUARD FUNCTION TIMEOUT 7200)
    endif()

    # Another configure may have finished the download while we waited.
    if(NOT EXISTS "${archive}")
        string(REGEX REPLACE "/+$" "" base "${url}")
        message(STATUS "Downloading ${filename}")
        # EXPECTED_HASH aborts CMake even on a 404. Verify the temporary
        # file explicitly so only transport failures allow a source build.
        alpha_download_package_v2("${base}/${filename}" "${archive}.part" status)

        list(GET status 0 code)

        if(NOT code EQUAL 0)
            file(REMOVE "${archive}.part")
            message(STATUS "Package ${filename} unavailable (${status})")
            return()
        endif()

        file(SHA256 "${archive}.part" actual_hash)
        if(NOT actual_hash STREQUAL expected_hash)
            file(REMOVE "${archive}.part")
            message(FATAL_ERROR "Downloaded package checksum mismatch: ${filename}")
        endif()
        file(RENAME "${archive}.part" "${archive}")
    endif()
    set(${out} "${archive}" PARENT_SCOPE)
endfunction()

function(alpha_resolve_prebuilt_v2 out)
    cmake_parse_arguments(
        PARSE_ARGV 1 P
        "OFFLINE"
        "CACHE_ROOT;PACKAGE_DIR;ARCHIVE;SHA256;MANIFEST;RECIPE;BASE_URL"
        ""
    )

    set(${out} "" PARENT_SCOPE)

    if(P_UNPARSED_ARGUMENTS OR P_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid prebuilt request")
    endif()

    foreach(field IN ITEMS
        CACHE_ROOT PACKAGE_DIR ARCHIVE
        SHA256 MANIFEST RECIPE
    )
        if(NOT P_${field})
            message(FATAL_ERROR
                "Missing prebuilt field: ${field}")
        endif()
    endforeach()

    foreach(field IN ITEMS CACHE_ROOT PACKAGE_DIR MANIFEST)
        if(NOT IS_ABSOLUTE "${P_${field}}")
            message(FATAL_ERROR
                "Absolute path required: ${field}")
        endif()
    endforeach()

    alpha_check_archive_id("${P_ARCHIVE}" "${P_SHA256}")
    string(TOLOWER "${P_SHA256}" expected_hash)

    alpha_manifest_matches_host("${P_MANIFEST}" compatible)

    if(NOT compatible)
        return()
    endif()

    alpha_acquire_toolchain_v2(root
        CACHE_ROOT "${P_CACHE_ROOT}"
        MANIFEST "${P_MANIFEST}"
        RECIPE "${P_RECIPE}"
        CACHE_ONLY
    )

    if(root)
        set(${out} "${root}" PARENT_SCOPE)
        return()
    endif()

    alpha_fetch_archive_v2(archive "${P_PACKAGE_DIR}" "${P_CACHE_ROOT}" "${P_ARCHIVE}"
        "${expected_hash}" "${P_BASE_URL}" "${P_OFFLINE}")
    if(NOT archive)
        return()
    endif()

    # Import verifies the archive hash again, including for local mirrors.
    alpha_package_v2_import(root
        ARCHIVE "${archive}"
        SHA256 "${expected_hash}"
        MANIFEST "${P_MANIFEST}"
        CACHE_ROOT "${P_CACHE_ROOT}"
        RECIPE "${P_RECIPE}"
    )

    set(${out} "${root}" PARENT_SCOPE)
endfunction()
