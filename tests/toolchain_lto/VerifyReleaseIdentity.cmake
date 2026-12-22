cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

include("${root}/cmake/toolchains/Manifest.cmake")

set(staging
    "${root}/build/tools/lto/release-staging/linux-linux-stripped")

set(work "${root}/build/validation/release-identity")

file(MAKE_DIRECTORY "${work}")

set(original "${staging}/manifest.json")

file(READ "${original}" json)

alpha_manifest_identity(original_key "${original}")

function(check_changed field value)

    string(JSON modified SET
        "${json}" "${field}" "${value}")

    set(path "${work}/${field}.json")

    file(WRITE "${path}" "${modified}")

    alpha_manifest_identity(changed_key "${path}")

    if(changed_key STREQUAL original_key)
        message(FATAL_ERROR
            "Identity collision: ${field}")
    endif()

    message(STATUS "${field} identity change: PASS")

endfunction()

string(REPEAT "0" 64 zeros)

check_changed(content_sha256 "\"${zeros}\"")

string(JSON legacy REMOVE
    "${json}" identity_revision)

set(legacy_path "${work}/legacy.json")

file(WRITE "${legacy_path}" "${legacy}")

alpha_manifest_identity(legacy_key "${legacy_path}")

if(legacy_key STREQUAL original_key)
    message(FATAL_ERROR "Legacy identity collision")
endif()

string(JSON legacy_modified SET
    "${legacy}" content_sha256 "\"${zeros}\"")

set(legacy_modified_path
    "${work}/legacy-modified.json")

file(WRITE
    "${legacy_modified_path}"
    "${legacy_modified}")

alpha_manifest_identity(
    legacy_modified_key "${legacy_modified_path}")

if(NOT legacy_key STREQUAL legacy_modified_key)
    message(FATAL_ERROR "Legacy identity behavior changed")
endif()

message(STATUS "Legacy compatibility: PASS")
message(STATUS "Original identity: ${original_key}")
message(STATUS "Legacy identity: ${legacy_key}")

message(STATUS "===== RELEASE IDENTITY: PASS =====")
