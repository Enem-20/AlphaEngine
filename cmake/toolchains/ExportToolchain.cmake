cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_LIST_DIR}/PackageV2.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/GCC/Recipes/Canadian/Validate.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/GCC/Recipes/ValidateLinux.cmake")

foreach(field IN ITEMS ALPHA_EXPORT_ROOT ALPHA_EXPORT_ARCHIVE)
    if(NOT IS_ABSOLUTE "${${field}}")
        message(FATAL_ERROR "Absolute path required: ${field}")
    endif()
endforeach()

set(manifest "${ALPHA_EXPORT_ROOT}/manifest.json")

alpha_manifest_get(host "${manifest}" host os)
alpha_manifest_get(T_TRIPLE "${manifest}" target triple)
alpha_manifest_get(T_VERSION "${manifest}" version)
alpha_manifest_get(T_LTO "${manifest}" features lto)


if(host STREQUAL "Windows")
    set(validator alpha_validate_gnu_canadian)
elseif(host STREQUAL "Linux")
    set(validator alpha_validate_gnu_linux)
else()
    message(FATAL_ERROR "Unsupported compiler host: ${host}")
endif()

alpha_package_v2_export(
    ROOT "${ALPHA_EXPORT_ROOT}"
    ARCHIVE "${ALPHA_EXPORT_ARCHIVE}"
    VALIDATOR "${validator}"
)
