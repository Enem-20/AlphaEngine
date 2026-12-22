include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Registry.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Existing.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../host-tools/HostABI.cmake")

# Recipes own installation details; the manager owns identity and locking.
function(alpha_register_toolchain_recipe)
    cmake_parse_arguments(PARSE_ARGV 0 R "" "NAME;PROVIDER;INSTALL;VALIDATE" "")
    if(R_UNPARSED_ARGUMENTS OR R_KEYWORDS_MISSING_VALUES OR NOT R_NAME MATCHES "^[A-Za-z0-9_]+$" OR NOT COMMAND "${R_INSTALL}" OR NOT COMMAND "${R_VALIDATE}")
        message(FATAL_ERROR "Invalid toolchain recipe: ${R_NAME}")
    endif()
    get_property(providers GLOBAL PROPERTY ALPHA_TOOLCHAIN_PROVIDERS)
    if(NOT R_PROVIDER IN_LIST providers)
        message(FATAL_ERROR "Unknown recipe provider: ${R_PROVIDER}")
    endif()
    get_property(existing GLOBAL PROPERTY "ALPHA_RECIPE_${R_NAME}_INSTALL")
    if(existing)
        message(FATAL_ERROR "Duplicate recipe: ${R_NAME}")
    endif()
    foreach(field IN ITEMS PROVIDER INSTALL VALIDATE)
        set_property(GLOBAL PROPERTY "ALPHA_RECIPE_${R_NAME}_${field}" "${R_${field}}")
    endforeach()
endfunction()

# Callback contract: install(prefix), validate(prefix, result_variable).
# Callbacks inherit request fields T_* and must not recursively acquire this key.
function(alpha_acquire_toolchain out)
    cmake_parse_arguments(PARSE_ARGV 1 T "RESUME;USE_IMPORT_IN_PLACE;CACHE_ONLY" "CACHE_ROOT;RECIPE;VERSION;TRIPLE;ABI;SYSROOT_ID;RECIPE_ID;IMPORT_ROOT" "")
    if(T_UNPARSED_ARGUMENTS OR T_KEYWORDS_MISSING_VALUES OR NOT IS_ABSOLUTE "${T_CACHE_ROOT}")
        message(FATAL_ERROR "Invalid toolchain acquisition request")
    endif()
    foreach(field IN ITEMS PROVIDER INSTALL VALIDATE)
        get_property(${field} GLOBAL PROPERTY "ALPHA_RECIPE_${T_RECIPE}_${field}")
        if(NOT ${field})
            message(FATAL_ERROR "Unknown or incomplete recipe: ${T_RECIPE}")
        endif()
    endforeach()
    if(T_USE_IMPORT_IN_PLACE)
        if(NOT IS_ABSOLUTE "${T_IMPORT_ROOT}" OR NOT IS_DIRECTORY "${T_IMPORT_ROOT}")
            message(FATAL_ERROR "An absolute existing IMPORT_ROOT is required")
        endif()
        cmake_language(CALL "${VALIDATE}" "${T_IMPORT_ROOT}" valid)
        if(NOT valid)
            message(FATAL_ERROR "Imported toolchain failed validation")
        endif()
        set(${out} "${T_IMPORT_ROOT}" PARENT_SCOPE)
        return()
    endif()
    cmake_host_system_information(RESULT host_arch QUERY OS_PLATFORM)
    alpha_host_abi(host_abi)
    alpha_toolchain_cache_key(key HOST_ABI "${host_abi}" HOST_OS "${CMAKE_HOST_SYSTEM_NAME}" HOST_ARCH "${host_arch}" TRIPLE "${T_TRIPLE}" PROVIDER "${PROVIDER}" VERSION "${T_VERSION}" ABI "${T_ABI}" SYSROOT_ID "${T_SYSROOT_ID}" RECIPE_ID "${T_RECIPE}:${T_RECIPE_ID}")
    set(entry "${T_CACHE_ROOT}/${key}")
    set(prefix "${entry}/install")
    file(MAKE_DIRECTORY "${entry}")
    file(LOCK "${entry}/lock" GUARD FUNCTION TIMEOUT 7200 RESULT_VARIABLE lock_result)
    if(NOT lock_result STREQUAL "0")
        message(FATAL_ERROR "Toolchain lock failed: ${lock_result}")
    endif()
    set(valid FALSE)
    if(EXISTS "${entry}/ready")
        file(READ "${entry}/ready" stamp)
        if(stamp STREQUAL "${key}\n")
            cmake_language(CALL "${VALIDATE}" "${prefix}" valid)
        endif()
    endif()
    if(NOT valid AND T_CACHE_ONLY)
        set(${out} "" PARENT_SCOPE)
        return()
    endif()
    if(NOT valid)
        if(NOT T_RESUME OR T_IMPORT_ROOT OR EXISTS "${entry}/ready")
            file(REMOVE_RECURSE "${prefix}")
        endif()
        file(REMOVE "${entry}/ready")
        file(MAKE_DIRECTORY "${prefix}")
        if(T_IMPORT_ROOT)
            if(NOT IS_ABSOLUTE "${T_IMPORT_ROOT}" OR NOT IS_DIRECTORY "${T_IMPORT_ROOT}")
                message(FATAL_ERROR "Invalid import root: ${T_IMPORT_ROOT}")
            endif()
            cmake_language(CALL "${VALIDATE}" "${T_IMPORT_ROOT}" valid)
            if(NOT valid)
                message(FATAL_ERROR "Imported toolchain failed validation")
            endif()
            file(COPY "${T_IMPORT_ROOT}/" DESTINATION "${prefix}" USE_SOURCE_PERMISSIONS)
        else()
            cmake_language(CALL "${INSTALL}" "${prefix}")
        endif()
        set(valid FALSE)
        cmake_language(CALL "${VALIDATE}" "${prefix}" valid)
        if(NOT valid)
            message(FATAL_ERROR "Toolchain validation failed: ${prefix}")
        endif()
        file(WRITE "${entry}/ready.tmp" "${key}\n")
        file(RENAME "${entry}/ready.tmp" "${entry}/ready")
    endif()
    set(${out} "${prefix}" PARENT_SCOPE)
endfunction()


# ============================================================
# Manifest-based toolchain lifecycle
# ============================================================

include("${CMAKE_CURRENT_LIST_DIR}/Manifest.cmake")

function(alpha_acquire_toolchain_v2 out)
    cmake_parse_arguments(
        PARSE_ARGV 1 T
        "CACHE_ONLY;RESUME"
        "CACHE_ROOT;MANIFEST;RECIPE;IMPORT_ROOT;PACKAGE_STAGE"
        ""
    )

    if(T_UNPARSED_ARGUMENTS OR T_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid toolchain v2 request")
    endif()

    foreach(field IN ITEMS CACHE_ROOT MANIFEST RECIPE)
        if(NOT T_${field})
            message(FATAL_ERROR
                "Missing toolchain request field: ${field}")
        endif()
    endforeach()

    if(NOT IS_ABSOLUTE "${T_CACHE_ROOT}")
        message(FATAL_ERROR "CACHE_ROOT must be absolute")
    endif()

    # IMPORT_ROOT is caller-owned, even if it happens to live under the cache.
    if(DEFINED T_PACKAGE_STAGE)
        string(LENGTH "${T_PACKAGE_STAGE}" token_length)
        set(stage "${T_CACHE_ROOT}/s/${T_PACKAGE_STAGE}")
        if(DEFINED T_IMPORT_ROOT OR NOT token_length EQUAL 16 OR
           NOT T_PACKAGE_STAGE MATCHES "^[A-Za-z0-9]+$" OR
           NOT T_MANIFEST STREQUAL "${stage}/manifest.json" OR
           IS_SYMLINK "${T_CACHE_ROOT}/s" OR IS_SYMLINK "${stage}" OR
           IS_SYMLINK "${stage}/install")
            message(FATAL_ERROR "Invalid toolchain package stage")
        endif()
        set(T_IMPORT_ROOT "${stage}/install")
    endif()

    alpha_manifest_identity(key "${T_MANIFEST}")

    alpha_manifest_get(T_VERSION "${T_MANIFEST}" version)
    alpha_manifest_get(T_LTO "${T_MANIFEST}" features lto)
    if(T_LTO AND T_RECIPE MATCHES "^GNU_(CANADIAN|LINUX_PACKAGE)$")
        file(READ "${T_MANIFEST}" requested)
        alpha_check_lto_stream("${requested}")
    endif()
    alpha_manifest_get(T_THREADS "${T_MANIFEST}" features threads)
    alpha_manifest_get(T_REFLECTION "${T_MANIFEST}" features reflection)

    alpha_manifest_get(T_TRIPLE "${T_MANIFEST}" target triple)
    alpha_manifest_get(T_ABI "${T_MANIFEST}" target abi)
    alpha_manifest_get(T_SYSROOT_ID "${T_MANIFEST}" target sysroot)

    alpha_manifest_get(T_HOST_OS "${T_MANIFEST}" host os)
    alpha_manifest_get(T_HOST_ARCH "${T_MANIFEST}" host arch)
    alpha_manifest_get(T_HOST_ABI "${T_MANIFEST}" host abi)

    alpha_manifest_get(T_BUILD_TRIPLE "${T_MANIFEST}" build triple)
    alpha_manifest_get(manifest_provider "${T_MANIFEST}" provider)

    foreach(field IN ITEMS PROVIDER INSTALL VALIDATE)
        get_property(${field} GLOBAL PROPERTY
            "ALPHA_RECIPE_${T_RECIPE}_${field}")

        if(NOT ${field})
            message(FATAL_ERROR
                "Incomplete toolchain recipe: ${T_RECIPE}")
        endif()
    endforeach()

    if(NOT PROVIDER STREQUAL manifest_provider)
        message(FATAL_ERROR "Manifest provider mismatch")
    endif()

    set(entry "${T_CACHE_ROOT}/v2/${key}")
    set(prefix "${entry}/install")

    file(MAKE_DIRECTORY "${entry}")

    file(LOCK "${entry}/lock"
        GUARD FUNCTION
        TIMEOUT 7200
        RESULT_VARIABLE lock_result)

    if(NOT lock_result STREQUAL "0")
        message(FATAL_ERROR
            "Toolchain lock failed: ${lock_result}")
    endif()

    set(valid FALSE)

    if(EXISTS "${entry}/ready" AND
       EXISTS "${prefix}/manifest.json")

        file(READ "${entry}/ready" stamp)

        alpha_manifest_identity(installed_key
            "${prefix}/manifest.json")

        if(stamp STREQUAL "${key}\n" AND
           installed_key STREQUAL key)

            if(T_LTO AND T_RECIPE STREQUAL "GNU_CANADIAN")
                alpha_verify_lto_binaries("${prefix}" "${requested}")
            endif()
            cmake_language(CALL "${VALIDATE}"
                "${prefix}" valid)

        endif()
    endif()

    if(valid)
        message(STATUS "Toolchain cache hit: ${key}")
        set(${out} "${prefix}" PARENT_SCOPE)
        return()
    endif()

    if(T_CACHE_ONLY)
        set(${out} "" PARENT_SCOPE)
        return()
    endif()

    # Never silently destroy an existing installation.
    if(EXISTS "${entry}/ready" OR IS_SYMLINK "${entry}/ready" OR
       (T_IMPORT_ROOT AND (EXISTS "${prefix}" OR IS_SYMLINK "${prefix}")))
        if(DEFINED T_PACKAGE_STAGE)
            file(REMOVE_RECURSE "${stage}")
        endif()
        message(FATAL_ERROR "Invalid or incomplete toolchain already exists: ${entry}")
    endif()

    if(T_IMPORT_ROOT)
        if(NOT IS_ABSOLUTE "${T_IMPORT_ROOT}" OR
           NOT IS_DIRECTORY "${T_IMPORT_ROOT}")
            message(FATAL_ERROR "Invalid toolchain import root")
        endif()

        if(NOT EXISTS "${T_IMPORT_ROOT}/manifest.json")
            message(FATAL_ERROR "Imported toolchain has no manifest")
        endif()

        alpha_manifest_identity(import_key
            "${T_IMPORT_ROOT}/manifest.json")

        if(NOT import_key STREQUAL key)
            message(FATAL_ERROR "Imported toolchain identity mismatch")
        endif()

        cmake_language(CALL "${VALIDATE}"
            "${T_IMPORT_ROOT}" valid)

        if(NOT valid)
            if(DEFINED T_PACKAGE_STAGE)
                file(REMOVE_RECURSE "${stage}")
            endif()
            message(FATAL_ERROR
                "Imported toolchain failed validation")
        endif()

        if(DEFINED T_PACKAGE_STAGE)
            # The entry lock serializes publication. On Unix, CMake implements
            # NO_REPLACE using a hard link, which cannot move directories.
            set(rename_options)
            if(CMAKE_HOST_WIN32)
                list(APPEND rename_options NO_REPLACE)
            endif()
            file(RENAME "${T_IMPORT_ROOT}" "${prefix}"
                RESULT move_result ${rename_options})
            if(NOT move_result STREQUAL "0")
                file(REMOVE_RECURSE "${stage}")
                message(FATAL_ERROR "Toolchain publication failed: ${move_result}")
            endif()
        else()
            file(MAKE_DIRECTORY "${prefix}")
            file(COPY "${T_IMPORT_ROOT}/"
                DESTINATION "${prefix}"
                USE_SOURCE_PERMISSIONS)
        endif()

    else()
        if(EXISTS "${prefix}" AND NOT T_RESUME)
            message(FATAL_ERROR
                "Incomplete installation; explicitly enable RESUME")
        endif()

        file(MAKE_DIRECTORY "${prefix}")

        cmake_language(CALL "${INSTALL}" "${prefix}")
    endif()

    set(valid FALSE)

    cmake_language(CALL "${VALIDATE}" "${prefix}" valid)

    if(NOT valid)
        if(DEFINED T_PACKAGE_STAGE)
            file(REMOVE_RECURSE "${prefix}" "${stage}")
        endif()
        message(FATAL_ERROR
            "Toolchain validation failed: ${prefix}")
    endif()

    if(NOT DEFINED T_PACKAGE_STAGE)
        file(COPY_FILE
            "${T_MANIFEST}"
            "${prefix}/manifest.json"
            ONLY_IF_DIFFERENT)
    endif()

    file(WRITE "${entry}/ready.tmp" "${key}\n")
    file(RENAME "${entry}/ready.tmp" "${entry}/ready")

    message(STATUS "Toolchain v2 ready: ${prefix}")

    set(${out} "${prefix}" PARENT_SCOPE)
endfunction()
