cmake_minimum_required(VERSION 3.30)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/Identity.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/BuildContext.cmake")

function(assert_equal actual expected)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR
            "Expected ${expected}, got ${actual}")
    endif()
endfunction()

set(linux x86_64-pc-linux-gnu)
set(windows x86_64-w64-mingw32)
set(ps1 mipsel-none-elf)

function(check_kind build host target expected)
    alpha_toolchain_build_kind(actual
        BUILD "${build}"
        HOST "${host}"
        TARGET "${target}"
    )

    assert_equal("${actual}" "${expected}")

    message(STATUS
        "${build} / ${host} / ${target}: ${actual}")
endfunction()

check_kind("${linux}" "${linux}" "${linux}" NATIVE)
check_kind("${linux}" "${linux}" "${windows}" CROSS)
check_kind("${linux}" "${linux}" "${ps1}" CROSS)
check_kind("${linux}" "${windows}" "${linux}" CANADIAN)
check_kind("${linux}" "${windows}" "${windows}" CROSS_BUILT_NATIVE)
check_kind("${linux}" "${windows}" "${ps1}" CANADIAN)

set(common
    PROVIDER GCC
    VERSION 16.2.0
    TARGET_TRIPLE mipsel-none-elf
    TARGET_ABI mips1-o32-soft
    SYSROOT_ID psn00bsdk-0.24
    RECIPE_ID ps1-gcc-v2
)

alpha_toolchain_identity(windows_key
    ${common}
    HOST_OS Windows
    HOST_ARCH AMD64
    HOST_ABI mingw-x64
)

alpha_toolchain_identity(normalized_key
    ${common}
    HOST_OS windows
    HOST_ARCH x86_64
    HOST_ABI mingw-x64
)

assert_equal("${windows_key}" "${normalized_key}")

alpha_toolchain_identity(linux_key
    ${common}
    HOST_OS Linux
    HOST_ARCH x86_64
    HOST_ABI glibc-2.35
)

if(windows_key STREQUAL linux_key)
    message(FATAL_ERROR "Different hosts produced identical keys")
endif()

string(LENGTH "${windows_key}" key_length)

assert_equal("${key_length}" 64)

alpha_toolchain_build_jobs(jobs
    MAX_JOBS 12
    MEMORY_PER_JOB 2048
)

if(jobs LESS 1 OR jobs GREATER 12)
    message(FATAL_ERROR "Invalid build job count: ${jobs}")
endif()

message(STATUS "Windows PS1 identity: ${windows_key}")
message(STATUS "Linux PS1 identity: ${linux_key}")
message(STATUS "Recommended build jobs: ${jobs}")

message(STATUS "ALL TOOLCHAIN IDENTITY TESTS PASSED")
