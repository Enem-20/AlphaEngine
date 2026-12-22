cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/PrebuiltV2.cmake")

string(RANDOM LENGTH 16 token)

set(work
    "${CMAKE_CURRENT_BINARY_DIR}/build/validation/package-v2-${token}")
if(DEFINED fixture_mode)
    set(work "${fixture_cache}/fixture")
endif()

set(source "${work}/source")
set(packages "${work}/packages")
set(cache "${work}/cache")

file(MAKE_DIRECTORY "${source}/bin" "${packages}")

alpha_toolchain_host_identity(host_os host_arch host_abi)

set(manifest "${source}/manifest.json")

set(document [=[
{
  "schema": 2,
  "provider": "GCC",
  "version": "16.2.0",
  "host": {
    "os": "",
    "arch": "",
    "abi": ""
  },
  "target": {
    "triple": "mipsel-none-elf",
    "abi": "mips1-o32-soft",
    "sysroot": "test-runtime"
  },
  "build": {
    "triple": "x86_64-pc-linux-gnu",
    "kind": "CROSS"
  },
  "sources": {
    "gcc": "78d4ac73dd391005b895a6148cd9831e28e1208b",
    "binutils": "6ce87bbc521cf46eaee9a1f7ef61cee2cdfb3e32"
  },
  "features": {
    "reflection": true,
    "lto": false,
    "exceptions": false,
    "threads": "none",
    "hosted": false
  }
}
]=])

string(JSON document SET "${document}"
    host os "\"${host_os}\"")

string(JSON document SET "${document}"
    host arch "\"${host_arch}\"")

string(JSON document SET "${document}"
    host abi "\"${host_abi}\"")

file(WRITE "${manifest}" "${document}")

file(WRITE "${source}/bin/compiler.test" "16.2.0")

set(header "include/c++/16.2.0/ext/pb_ds/detail/cc_hash_table_map_/constructor_destructor_no_store_hash_fn_imps.hpp")
file(WRITE "${source}/${header}" "nested sysroot header")

function(test_validate prefix out)
    set(${out} FALSE PARENT_SCOPE)

    if(prefix MATCHES "/s/[A-Za-z0-9]+/install$" AND NOT prefix STREQUAL user_root)
        set_property(GLOBAL PROPERTY validated_stage "${prefix}")
    elseif(prefix MATCHES "/v2/[a-f0-9]+/install$")
        get_property(stage GLOBAL PROPERTY validated_stage)
        if(EXISTS "${stage}")
            message(FATAL_ERROR "Package installation was copied instead of moved")
        endif()
        if(fixture_mode STREQUAL "rollback")
            return()
        endif()
    endif()

    if(EXISTS "${prefix}/bin/compiler.test")
        file(READ "${prefix}/bin/compiler.test" version)

        if(version STREQUAL "16.2.0")
            set(${out} TRUE PARENT_SCOPE)
        endif()
    endif()
endfunction()

function(test_install prefix)
    message(FATAL_ERROR
        "Source build must not run during package import")
endfunction()

alpha_register_toolchain_recipe(
    NAME GNU_PACKAGE_V2_TEST
    PROVIDER GCC
    INSTALL test_install
    VALIDATE test_validate
)

set(name "gcc-test-16.2.0.tar.gz")
set(archive "${packages}/${name}")

# Exercise the production resolver without contacting a real release.
function(alpha_download_package_v2 url path result)
    if(NOT url STREQUAL "https://mirror.invalid/toolchains/${name}")
        message(FATAL_ERROR "Unexpected package URL: ${url}")
    endif()
    file(WRITE "${path}" "partial transfer")
    if(transfer STREQUAL "missing")
        set(${result} "22;HTTP error" PARENT_SCOPE)
        return()
    elseif(transfer STREQUAL "complete")
        file(COPY_FILE "${packages}/${name}" "${path}")
    elseif(NOT fixture_mode STREQUAL "checksum")
        message(FATAL_ERROR "Unexpected download")
    endif()
    set(${result} "0;OK" PARENT_SCOPE)
endfunction()

set(remote "https://mirror.invalid/toolchains/")
if(fixture_mode STREQUAL "checksum")
    file(SHA256 "${fixture_archive}" digest)
    alpha_resolve_prebuilt_v2(unexpected CACHE_ROOT "${fixture_cache}"
        PACKAGE_DIR "${packages}" ARCHIVE "${name}" SHA256 "${digest}"
        MANIFEST "${manifest}" RECIPE GNU_PACKAGE_V2_TEST BASE_URL "${remote}")
    message(FATAL_ERROR "Invalid transfer accepted")
endif()

if(DEFINED fixture_mode)
    file(SHA256 "${fixture_archive}" digest)
    alpha_package_v2_import(unexpected
        CACHE_ROOT "${fixture_cache}"
        ARCHIVE "${fixture_archive}"
        SHA256 "${digest}"
        MANIFEST "${manifest}"
        RECIPE GNU_PACKAGE_V2_TEST)
    message(FATAL_ERROR "Invalid package publication accepted")
endif()

alpha_package_v2_export(
    ROOT "${source}"
    ARCHIVE "${archive}"
    VALIDATOR test_validate
)

if(NOT EXISTS "${archive}")
    message(FATAL_ERROR "Package export failed")
endif()

file(SHA256 "${archive}" digest)

message(STATUS "Package export: PASS")

# The environment can point at an old, read-only mirror. Try the shared
# archive cache before downloading, even with no unpacked compiler yet.
set(shared "${work}/shared")
set(stale "${work}/old-mirror")
file(MAKE_DIRECTORY "${shared}/packages")
file(COPY_FILE "${archive}" "${shared}/packages/${name}")
file(WRITE "${stale}/old-release.tar.gz" "old")
alpha_resolve_prebuilt_v2(cached CACHE_ROOT "${shared}" PACKAGE_DIR "${stale}"
    ARCHIVE "${name}" SHA256 "${digest}" MANIFEST "${manifest}"
    RECIPE GNU_PACKAGE_V2_TEST BASE_URL "${remote}")
if(NOT EXISTS "${cached}/bin/compiler.test" OR EXISTS "${stale}/${name}" OR EXISTS "${stale}/${name}.lock")
    message(FATAL_ERROR "Failed to import directly from the shared cache")
endif()
file(WRITE "${stale}/${name}" "damaged")
alpha_archive_path(preferred "${stale}" "${shared}" "${name}")
if(NOT preferred STREQUAL "${stale}/${name}")
    message(FATAL_ERROR "A shared archive would hide a damaged local package")
endif()
message(STATUS "Shared archive fallback and mirror precedence: PASS")

set(download CACHE_ROOT "${work}/download-cache" PACKAGE_DIR "${work}/mirror"
    ARCHIVE "${name}" SHA256 "${digest}" MANIFEST "${manifest}"
    RECIPE GNU_PACKAGE_V2_TEST BASE_URL "${remote}")
alpha_resolve_prebuilt_v2(skipped ${download} OFFLINE)
set(transfer missing)
alpha_resolve_prebuilt_v2(missing ${download})
if(skipped OR missing OR EXISTS "${work}/mirror/${name}" OR EXISTS "${work}/mirror/${name}.part")
    message(FATAL_ERROR "Failed transfer left an invalid package")
endif()
set(transfer complete)
alpha_resolve_prebuilt_v2(downloaded ${download})
if(NOT EXISTS "${downloaded}/bin/compiler.test" OR NOT EXISTS "${work}/mirror/${name}")
    message(FATAL_ERROR "Remote package was not installed")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -Dfixture_mode=checksum
    "-Dfixture_archive=${archive}" "-Dfixture_cache=${work}/bad" -P "${CMAKE_CURRENT_LIST_FILE}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "Downloaded package checksum mismatch"
   OR EXISTS "${work}/bad/fixture/packages/${name}" OR EXISTS "${work}/bad/fixture/packages/${name}.part")
    message(FATAL_ERROR "Checksum validation or cleanup failed: ${error}")
endif()
message(STATUS "Package downloads, offline, transfer failure and corrupt content: PASS")

set(args
    CACHE_ROOT "${cache}"
    PACKAGE_DIR "${packages}"
    ARCHIVE "${name}"
    SHA256 "${digest}"
    MANIFEST "${manifest}"
    RECIPE GNU_PACKAGE_V2_TEST
    OFFLINE
)

alpha_resolve_prebuilt_v2(first ${args})

if(NOT EXISTS "${first}/bin/compiler.test")
    message(FATAL_ERROR "Package import failed")
endif()

get_property(validated GLOBAL PROPERTY validated_stage)
file(GLOB leftovers "${cache}/s/*")
if(NOT validated OR leftovers)
    message(FATAL_ERROR "Package staging or cleanup failed")
endif()
file(READ "${first}/${header}" contents)
file(SHA256 "${archive}" after)
if(NOT contents STREQUAL "nested sysroot header" OR NOT digest STREQUAL after)
    message(FATAL_ERROR "Package contents changed during import")
endif()

message(STATUS "Package import: PASS")

alpha_resolve_prebuilt_v2(second ${args})

if(NOT first STREQUAL second)
    message(FATAL_ERROR "Package cache mismatch")
endif()

message(STATUS "Package cache reuse: PASS")

alpha_manifest_identity(expected "${manifest}")
alpha_manifest_identity(actual "${first}/manifest.json")

if(NOT expected STREQUAL actual)
    message(FATAL_ERROR "Imported manifest mismatch")
endif()

message(STATUS "Manifest identity: PASS")

# An external import can resemble a package stage and must still survive.
set(manual "${work}/manual")
set(user_root "${manual}/s/${token}/install")
file(COPY "${source}/" DESTINATION "${user_root}")
alpha_acquire_toolchain_v2(manual_result
    CACHE_ROOT "${manual}"
    MANIFEST "${manifest}"
    RECIPE GNU_PACKAGE_V2_TEST
    IMPORT_ROOT "${user_root}")
if(NOT EXISTS "${user_root}/bin/compiler.test" OR
   NOT EXISTS "${manual_result}/bin/compiler.test")
    message(FATAL_ERROR "External IMPORT_ROOT was consumed")
endif()

foreach(mode IN ITEMS rollback collision)
    set(test_cache "${work}/${mode}")
    set(entry "${test_cache}/v2/${expected}")
    if(mode STREQUAL "collision")
        file(WRITE "${entry}/install/sentinel" "existing data")
        set(reason "incomplete toolchain already exists")
    else()
        set(reason "Toolchain validation failed")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-Dfixture_mode=${mode}"
            "-Dfixture_archive=${archive}"
            "-Dfixture_cache=${test_cache}"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    file(GLOB partial "${test_cache}/s/*")
    if(status STREQUAL "0" OR NOT error MATCHES "${reason}" OR
       partial OR EXISTS "${entry}/ready")
        message(FATAL_ERROR "Package ${mode} failed: ${error}")
    endif()
    if(mode STREQUAL "collision")
        if(NOT EXISTS "${entry}/install/sentinel" OR EXISTS "${entry}/install/bin")
            message(FATAL_ERROR "Existing installation was changed")
        endif()
    elseif(EXISTS "${entry}/install")
        message(FATAL_ERROR "Failed installation was not rolled back")
    endif()
endforeach()

file(REMOVE_RECURSE "${work}")

message(STATUS "ALL PACKAGE V2 TESTS PASSED")
