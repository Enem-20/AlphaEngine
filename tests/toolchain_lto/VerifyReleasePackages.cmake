cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

set(tools "${root}/cmake/toolchains")
set(packages "${root}/build/packages/v2-lto")

include("${tools}/Manifest.cmake")
include("${tools}/GCC/Recipes/ValidateLinux.cmake")
include("${tools}/GCC/Recipes/Canadian/Validate.cmake")


string(RANDOM LENGTH 12 token)

set(work
    "${root}/build/validation/release-packages-${token}")

file(MAKE_DIRECTORY "${work}")

set(lock "${packages}/Toolchains.v2.lock.json")

file(READ "${lock}" lock_json)

set(identities)
set(passed 0)

foreach(host IN ITEMS linux-x86_64 windows-x86_64)

    foreach(target IN ITEMS
        linux-x86_64
        windows-x86_64
        ps1-mipsel
    )

        message(STATUS "")
        message(STATUS "===== ${host} -> ${target} =====")

        string(JSON entry GET
            "${lock_json}" packages "${host}" "${target}")

        string(JSON archive_name GET "${entry}" archive)
        string(JSON expected_sha GET "${entry}" sha256)
        string(JSON expected_manifest GET "${entry}" manifest)

        set(archive "${packages}/${archive_name}")

        file(SHA256 "${archive}" actual_sha)

        if(NOT actual_sha STREQUAL expected_sha)
            message(FATAL_ERROR "Archive checksum mismatch")
        endif()

        message(STATUS "Archive checksum: PASS")

        set(destination "${work}/${host}/${target}")

        file(MAKE_DIRECTORY "${destination}")

        file(ARCHIVE_EXTRACT
            INPUT "${archive}"
            DESTINATION "${destination}")

        set(prefix "${destination}/install")
        set(manifest "${prefix}/manifest.json")

        file(READ "${manifest}" installed_manifest)
        file(READ "${destination}/manifest.json" outer_manifest)

        string(JSON equal EQUAL
            "${expected_manifest}" "${installed_manifest}")

        if(NOT equal)
            message(FATAL_ERROR "Lock manifest mismatch")
        endif()

        string(JSON equal EQUAL
            "${outer_manifest}" "${installed_manifest}")

        if(NOT equal)
            message(FATAL_ERROR "Archive manifest mismatch")
        endif()

        alpha_manifest_identity(identity "${manifest}")

        if(identity IN_LIST identities)
            message(FATAL_ERROR "Duplicate package identity")
        endif()

        list(APPEND identities "${identity}")

        alpha_manifest_get(T_TRIPLE
            "${manifest}" target triple)

        alpha_manifest_get(T_VERSION
            "${manifest}" version)

        alpha_manifest_get(T_LTO
            "${manifest}" features lto)

        if(NOT T_LTO)
            message(FATAL_ERROR "LTO support required")
        endif()

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -P
                "${tools}/Release.cmake" -- verify
                "${prefix}"
                --require-lto
            COMMAND_ERROR_IS_FATAL ANY
        )

        set(portability_args)

        if(host STREQUAL "windows-x86_64")
            list(APPEND portability_args --windows)
        endif()

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -P
                "${tools}/Release.cmake" -- check
                "${prefix}"
                ${portability_args}
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(host STREQUAL "linux-x86_64")

            alpha_validate_gnu_linux("${prefix}" valid)

        else()

            alpha_validate_gnu_canadian("${prefix}" valid)

        endif()

        if(NOT valid)
            message(FATAL_ERROR
                "Relocated compiler validation failed")
        endif()

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -P
                "${tools}/Release.cmake" -- verify
                "${prefix}"
                --require-lto
            COMMAND_ERROR_IS_FATAL ANY
        )

        math(EXPR passed "${passed} + 1")

        message(STATUS "Identity: ${identity}")
        message(STATUS "Install root: ${prefix}")
        message(STATUS "Relocated compiler: PASS")

    endforeach()

endforeach()

if(NOT passed EQUAL 6)
    message(FATAL_ERROR "Incomplete release validation")
endif()

file(WRITE
    "${root}/build/validation/release-packages.path"
    "${work}\n")

message(STATUS "Validation root: ${work}")
message(STATUS "Packages passed: ${passed}/6")
message(STATUS "===== RELEASE PACKAGE VALIDATION: PASS =====")
