include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Lifecycle.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Manifest.cmake")

function(alpha_package_v2_export)
    cmake_parse_arguments(
        PARSE_ARGV 0 P
        ""
        "ROOT;ARCHIVE;VALIDATOR"
        ""
    )

    if(P_UNPARSED_ARGUMENTS OR P_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid package export request")
    endif()

    foreach(field IN ITEMS ROOT ARCHIVE)
        if(NOT IS_ABSOLUTE "${P_${field}}")
            message(FATAL_ERROR
                "Absolute path required: ${field}")
        endif()
    endforeach()

    if(NOT IS_DIRECTORY "${P_ROOT}")
        message(FATAL_ERROR "Missing toolchain: ${P_ROOT}")
    endif()

    if(NOT COMMAND "${P_VALIDATOR}")
        message(FATAL_ERROR "Package validator is required")
    endif()

    set(manifest "${P_ROOT}/manifest.json")

    alpha_manifest_identity(key "${manifest}")

    cmake_language(CALL "${P_VALIDATOR}" "${P_ROOT}" valid)

    if(NOT valid)
        message(FATAL_ERROR "Toolchain export validation failed")
    endif()

    get_filename_component(parent "${P_ARCHIVE}" DIRECTORY)

    file(MAKE_DIRECTORY "${parent}")

    file(LOCK "${P_ARCHIVE}.lock"
        GUARD FUNCTION
        TIMEOUT 7200)

    if(EXISTS "${P_ARCHIVE}")
        message(FATAL_ERROR
            "Package already exists: ${P_ARCHIVE}")
    endif()

    string(RANDOM LENGTH 16 token)

    set(stage "${parent}/.alpha-export-${token}")

    file(MAKE_DIRECTORY "${stage}/install")

    file(COPY "${P_ROOT}/"
        DESTINATION "${stage}/install"
        USE_SOURCE_PERMISSIONS)

    file(COPY_FILE
        "${manifest}"
        "${stage}/manifest.json")

    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar
            czf "${P_ARCHIVE}.tmp"
            manifest.json install
        WORKING_DIRECTORY "${stage}"
        RESULT_VARIABLE status
    )

    file(REMOVE_RECURSE "${stage}")

    if(NOT status STREQUAL "0")
        file(REMOVE "${P_ARCHIVE}.tmp")
        message(FATAL_ERROR "Package creation failed")
    endif()

    file(SHA256 "${P_ARCHIVE}.tmp" digest)

    file(RENAME
        "${P_ARCHIVE}.tmp"
        "${P_ARCHIVE}")

    file(WRITE "${P_ARCHIVE}.sha256"
        "${digest}\n")

    message(STATUS "Package: ${P_ARCHIVE}")
    message(STATUS "Identity: ${key}")
    message(STATUS "SHA256: ${digest}")
endfunction()

function(alpha_package_v2_import out)
    cmake_parse_arguments(
        PARSE_ARGV 1 P
        ""
        "ARCHIVE;SHA256;MANIFEST;CACHE_ROOT;RECIPE"
        ""
    )

    if(P_UNPARSED_ARGUMENTS OR P_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid package import request")
    endif()

    foreach(field IN ITEMS
        ARCHIVE SHA256 MANIFEST CACHE_ROOT RECIPE
    )
        if(NOT P_${field})
            message(FATAL_ERROR
                "Missing package field: ${field}")
        endif()
    endforeach()

    foreach(field IN ITEMS ARCHIVE MANIFEST CACHE_ROOT)
        if(NOT IS_ABSOLUTE "${P_${field}}")
            message(FATAL_ERROR
                "Absolute path required: ${field}")
        endif()
    endforeach()

    string(LENGTH "${P_SHA256}" length)

    if(NOT length EQUAL 64 OR
       NOT P_SHA256 MATCHES "^[0-9a-fA-F]+$")
        message(FATAL_ERROR "Invalid package SHA256")
    endif()

    string(TOLOWER "${P_SHA256}" expected_hash)

    file(SHA256 "${P_ARCHIVE}" actual_hash)

    if(NOT actual_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Package checksum mismatch")
    endif()

    alpha_manifest_identity(expected_key "${P_MANIFEST}")

    alpha_manifest_matches_host("${P_MANIFEST}" compatible)

    if(NOT compatible)
        message(FATAL_ERROR
            "Package HOST differs from current system")
    endif()

    alpha_acquire_toolchain_v2(cached
        CACHE_ROOT "${P_CACHE_ROOT}"
        MANIFEST "${P_MANIFEST}"
        RECIPE "${P_RECIPE}"
        CACHE_ONLY
    )

    if(cached)
        set(${out} "${cached}" PARENT_SCOPE)
        return()
    endif()

    string(RANDOM LENGTH 16 token)

    # Keep the extraction path short for Windows sysroot entries.
    set(stage "${P_CACHE_ROOT}/s/${token}")
    if(EXISTS "${stage}" OR IS_SYMLINK "${stage}" OR
       IS_SYMLINK "${P_CACHE_ROOT}/s")
        message(FATAL_ERROR "Unsafe toolchain staging directory: ${stage}")
    endif()
    file(MAKE_DIRECTORY "${stage}")

    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar xf "${P_ARCHIVE}"
        WORKING_DIRECTORY "${stage}"
        RESULT_VARIABLE status
    )
    if(NOT status STREQUAL "0" OR
       NOT IS_DIRECTORY "${stage}/install" OR IS_SYMLINK "${stage}/install")
        file(REMOVE_RECURSE "${stage}")
        message(FATAL_ERROR "Toolchain extraction failed: ${P_ARCHIVE}")
    endif()

    foreach(path IN ITEMS
        manifest.json
        install/manifest.json
    )
        if(NOT EXISTS "${stage}/${path}" OR
           IS_SYMLINK "${stage}/${path}" OR IS_DIRECTORY "${stage}/${path}")
            file(REMOVE_RECURSE "${stage}")
            message(FATAL_ERROR
                "Package manifest missing: ${path}")
        endif()

        alpha_manifest_identity(actual_key "${stage}/${path}")

        if(NOT actual_key STREQUAL expected_key)
            file(REMOVE_RECURSE "${stage}")
            message(FATAL_ERROR "Package identity mismatch")
        endif()
    endforeach()

    alpha_acquire_toolchain_v2(root
        CACHE_ROOT "${P_CACHE_ROOT}"
        MANIFEST "${stage}/manifest.json"
        RECIPE "${P_RECIPE}"
        PACKAGE_STAGE "${token}"
    )

    file(REMOVE_RECURSE "${stage}")

    set(${out} "${root}" PARENT_SCOPE)
endfunction()
