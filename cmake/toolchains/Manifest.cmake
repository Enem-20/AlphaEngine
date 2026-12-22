include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Identity.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/BuildContext.cmake")

function(alpha_manifest_get out manifest)
    if(NOT EXISTS "${manifest}" OR IS_DIRECTORY "${manifest}")
        message(FATAL_ERROR "Missing manifest: ${manifest}")
    endif()

    file(READ "${manifest}" document)

    string(JSON value ERROR_VARIABLE error
        GET "${document}" ${ARGN})

    if(NOT error STREQUAL "NOTFOUND")
        message(FATAL_ERROR
            "Invalid manifest field ${ARGN}: ${error}")
    endif()

    set(${out} "${value}" PARENT_SCOPE)
endfunction()

function(alpha_check_lto_stream document)
    string(JSON lto GET "${document}" features lto)
    if(NOT lto)
        return()
    endif()
    string(JSON version GET "${document}" version)
    string(JSON stream ERROR_VARIABLE missing GET "${document}" features lto_compatibility)
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GCC/LTO.json" supported)
    string(JSON expected ERROR_VARIABLE unknown GET "${supported}" "${version}")
    if(missing OR unknown OR NOT stream STREQUAL expected)
        message(FATAL_ERROR
            "Incompatible GCC ${version} LTO stream. Update the toolchain packages "
            "and lock, then reconfigure with --fresh to rebuild old objects.")
    endif()
endfunction()

function(alpha_verify_lto_binaries root document)
    string(JSON triple GET "${document}" target triple)
    string(JSON version GET "${document}" version)
    foreach(name IN ITEMS cc1 cc1plus lto1 lto-dump)
        if(name STREQUAL "lto-dump")
            set(relative "bin/${triple}-lto-dump.exe")
            if(NOT EXISTS "${root}/${relative}")
                set(relative "bin/lto-dump.exe")
            endif()
        else()
            set(relative "libexec/gcc/${triple}/${version}/${name}.exe")
        endif()
        string(JSON expected GET "${document}" components "${relative}")
        file(SHA256 "${root}/${relative}" actual)
        if(NOT actual STREQUAL expected)
            message(FATAL_ERROR "Cached LTO binary does not match the package: ${root}/${relative}")
        endif()
    endforeach()
endfunction()

function(alpha_manifest_identity out manifest)
    alpha_manifest_get(schema "${manifest}" schema)

    if(NOT schema STREQUAL "2")
        message(FATAL_ERROR
            "Unsupported manifest schema: ${schema}")
    endif()

    alpha_manifest_get(provider "${manifest}" provider)
    alpha_manifest_get(version "${manifest}" version)

    alpha_manifest_get(host_os "${manifest}" host os)
    alpha_manifest_get(host_arch "${manifest}" host arch)
    alpha_manifest_get(host_abi "${manifest}" host abi)

    alpha_manifest_get(triple "${manifest}" target triple)
    alpha_manifest_get(abi "${manifest}" target abi)
    alpha_manifest_get(sysroot "${manifest}" target sysroot)

    alpha_manifest_get(gcc "${manifest}" sources gcc)
    alpha_manifest_get(binutils "${manifest}" sources binutils)

    alpha_manifest_get(reflection "${manifest}" features reflection)
    alpha_manifest_get(lto "${manifest}" features lto)
    alpha_manifest_get(exceptions "${manifest}" features exceptions)
    alpha_manifest_get(threads "${manifest}" features threads)
    alpha_manifest_get(hosted "${manifest}" features hosted)

    string(CONCAT configuration
        "manifest-v2\n"
        "gcc=${gcc}\n"
        "binutils=${binutils}\n"
        "reflection=${reflection}\n"
        "lto=${lto}\n"
        "exceptions=${exceptions}\n"
        "threads=${threads}\n"
        "hosted=${hosted}\n"
    )

    file(READ "${manifest}" manifest_json)
    string(JSON stream ERROR_VARIABLE missing
        GET "${manifest_json}" features lto_compatibility)
    if(NOT missing)
        string(APPEND configuration "lto_compatibility=${stream}\n")
    endif()

    string(JSON identity_revision
        ERROR_VARIABLE identity_error
        GET "${manifest_json}" identity_revision)

    if(identity_error STREQUAL "NOTFOUND")

        if(NOT identity_revision STREQUAL "2")
            message(FATAL_ERROR
                "Unsupported manifest identity revision")
        endif()

        foreach(field IN ITEMS sources features build content_sha256)

            string(JSON identity_value
                GET "${manifest_json}" "${field}")

            string(APPEND configuration
                "${field}=${identity_value}
")

        endforeach()

        string(APPEND configuration
            "identity_revision=2
")

    endif()

    string(SHA256 recipe_id "${configuration}")

    alpha_toolchain_identity(key
        PROVIDER "${provider}"
        VERSION "${version}"
        HOST_OS "${host_os}"
        HOST_ARCH "${host_arch}"
        HOST_ABI "${host_abi}"
        TARGET_TRIPLE "${triple}"
        TARGET_ABI "${abi}"
        SYSROOT_ID "${sysroot}"
        RECIPE_ID "${recipe_id}"
    )

    set(${out} "${key}" PARENT_SCOPE)
endfunction()

function(alpha_manifest_check_linux_abi manifest out)

    set(${out} FALSE PARENT_SCOPE)

    alpha_manifest_get(abi "${manifest}" host abi)

    if(NOT abi MATCHES "^(linux-)?glibc-([0-9]+[.][0-9]+)(-|$)")
        message(STATUS "Unknown Linux HOST ABI: ${abi}")
        return()
    endif()

    set(required "${CMAKE_MATCH_2}")

    find_program(getconf_tool
        NAMES getconf
        NO_CMAKE_FIND_ROOT_PATH
        NO_CACHE)

    if(NOT getconf_tool)
        return()
    endif()

    execute_process(
        COMMAND "${getconf_tool}" GNU_LIBC_VERSION
        OUTPUT_VARIABLE actual
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE status
    )

    if(NOT status STREQUAL "0" OR
       NOT actual MATCHES "^glibc ([0-9]+[.][0-9]+)$")
        return()
    endif()

    set(installed "${CMAKE_MATCH_1}")

    if(installed VERSION_LESS required)
        message(STATUS
            "Incompatible HOST glibc: ${installed}; required ${required}")
        return()
    endif()

    set(${out} TRUE PARENT_SCOPE)

endfunction()

function(alpha_manifest_matches_host manifest out)
    set(${out} FALSE PARENT_SCOPE)

    alpha_manifest_get(expected_os "${manifest}" host os)
    alpha_manifest_get(expected_arch "${manifest}" host arch)

    cmake_host_system_information(
        RESULT actual_arch
        QUERY OS_PLATFORM
    )

    string(TOLOWER "${expected_os}" expected_os)
    string(TOLOWER "${CMAKE_HOST_SYSTEM_NAME}" actual_os)

    if(expected_os STREQUAL "macos")
        set(expected_os darwin)
    endif()
    string(TOLOWER "${expected_arch}" expected_arch)
    string(TOLOWER "${actual_arch}" actual_arch)

    foreach(variable IN ITEMS expected_arch actual_arch)
        if("${${variable}}" MATCHES "^(amd64|x64|x86_64)$")
            set(${variable} x86_64)
        elseif("${${variable}}" MATCHES "^(arm64|aarch64)$")
            set(${variable} aarch64)
        endif()
    endforeach()

    if(NOT expected_os STREQUAL actual_os OR
       NOT expected_arch STREQUAL actual_arch)
        return()
    endif()

    if(actual_os STREQUAL "linux")

        alpha_manifest_check_linux_abi(
            "${manifest}" compatible)

        if(NOT compatible)
            return()
        endif()

    endif()

    set(${out} TRUE PARENT_SCOPE)
endfunction()
