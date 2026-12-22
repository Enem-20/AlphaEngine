cmake_minimum_required(VERSION 3.30)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/Lifecycle.cmake")

string(RANDOM LENGTH 16 token)

set(work
    "${CMAKE_CURRENT_BINARY_DIR}/build/validation/manifest-${token}")

file(MAKE_DIRECTORY "${work}")

set(manifest "${work}/manifest.json")

file(WRITE "${manifest}" [=[
{
  "schema": 2,
  "provider": "GCC",
  "version": "16.2.0",
  "host": {
    "os": "Windows",
    "arch": "x86_64",
    "abi": "windows-x64"
  },
  "target": {
    "triple": "mipsel-none-elf",
    "abi": "mips1-o32-soft",
    "sysroot": "psn00bsdk-0.24"
  },
  "build": {
    "triple": "x86_64-pc-linux-gnu",
    "kind": "CANADIAN"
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

alpha_manifest_identity(original "${manifest}")

string(LENGTH "${original}" length)

if(NOT length EQUAL 64)
    message(FATAL_ERROR "Invalid manifest identity")
endif()

file(READ "${manifest}" document)

string(JSON native_document SET "${document}"
    build triple "\"x86_64-w64-mingw32\"")

string(JSON native_document SET "${native_document}"
    build kind "\"CROSS\"")

set(native_manifest "${work}/native-manifest.json")

file(WRITE "${native_manifest}" "${native_document}")

alpha_manifest_identity(native "${native_manifest}")

if(NOT original STREQUAL native)
    message(FATAL_ERROR
        "Build provenance incorrectly affects identity")
endif()

message(STATUS "Build provenance independence: PASS")

string(JSON modified SET "${document}"
    features lto true)

file(WRITE "${work}/modified.json" "${modified}")

alpha_manifest_identity(changed "${work}/modified.json")

if(original STREQUAL changed)
    message(FATAL_ERROR
        "Different compiler features produced identical identity")
endif()

message(STATUS "Feature identity: PASS")

string(JSON tagged SET "${modified}" features lto_compatibility "\"real192-v1\"")
alpha_check_lto_stream("${tagged}")
file(WRITE "${work}/tagged.json" "${tagged}")
alpha_manifest_identity(stream_key "${work}/tagged.json")
if(stream_key STREQUAL changed)
    message(FATAL_ERROR "LTO stream missing from cache key")
endif()
file(WRITE "${work}/reject.cmake"
    "cmake_minimum_required(VERSION 3.30)\n"
    "include(\"${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/Manifest.cmake\")\n"
    "file(READ \"${work}/unsupported.json\" data)\n"
    "alpha_check_lto_stream(\"\${data}\")\n")
string(JSON old SET "${modified}" features lto_compatibility "\"real160\"")
foreach(fixture IN ITEMS modified old)
    file(WRITE "${work}/unsupported.json" "${${fixture}}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -P "${work}/reject.cmake"
        RESULT_VARIABLE rc ERROR_VARIABLE diagnostic)
    if(rc STREQUAL "0" OR NOT diagnostic MATCHES "Incompatible GCC")
        message(FATAL_ERROR "Legacy IR was not rejected: ${diagnostic}")
    endif()
endforeach()
message(STATUS "LTO format migration: PASS")

function(test_install prefix)
    file(MAKE_DIRECTORY "${prefix}/bin")
    file(WRITE "${prefix}/bin/compiler.test" "16.2.0")
    file(APPEND "${work}/install-count" "install\n")
endfunction()

function(test_validate prefix out)
    set(valid FALSE)

    if(EXISTS "${prefix}/bin/compiler.test")
        file(READ "${prefix}/bin/compiler.test" version)

        if(version STREQUAL "16.2.0")
            set(valid TRUE)
        endif()
    endif()

    set(${out} "${valid}" PARENT_SCOPE)
endfunction()

alpha_register_toolchain_recipe(
    NAME GNU_MANIFEST_TEST
    PROVIDER GCC
    INSTALL test_install
    VALIDATE test_validate
)

set(args
    CACHE_ROOT "${work}/cache"
    MANIFEST "${manifest}"
    RECIPE GNU_MANIFEST_TEST
)

alpha_acquire_toolchain_v2(missing ${args} CACHE_ONLY)

if(missing)
    message(FATAL_ERROR "Unexpected cache hit")
endif()

message(STATUS "Cache-only miss: PASS")

alpha_acquire_toolchain_v2(first ${args})
alpha_acquire_toolchain_v2(second ${args})
alpha_acquire_toolchain_v2(third ${args} CACHE_ONLY)

if(NOT first STREQUAL second OR
   NOT first STREQUAL third)
    message(FATAL_ERROR "Inconsistent cache paths")
endif()

file(READ "${work}/install-count" installs)

if(NOT installs STREQUAL "install\n")
    message(FATAL_ERROR "Toolchain installed more than once")
endif()

message(STATUS "Lifecycle installation and reuse: PASS")

alpha_acquire_toolchain_v2(imported
    CACHE_ROOT "${work}/import-cache"
    MANIFEST "${manifest}"
    RECIPE GNU_MANIFEST_TEST
    IMPORT_ROOT "${first}"
)

if(NOT EXISTS "${imported}/bin/compiler.test")
    message(FATAL_ERROR "Imported toolchain missing")
endif()

message(STATUS "Toolchain import: PASS")

file(REMOVE_RECURSE "${work}")

message(STATUS "ALL MANIFEST AND LIFECYCLE V2 TESTS PASSED")
