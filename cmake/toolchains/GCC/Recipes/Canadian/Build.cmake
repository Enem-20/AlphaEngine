cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_LIST_DIR}/Environment.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HostDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Binutils.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Compiler.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Runtime.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Validate.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../../BuildContext.cmake")

if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Canadian build currently requires Linux")
endif()

foreach(field IN ITEMS
    BUILD_TRIPLE
    HOST_TRIPLE
    TARGET_TRIPLE
    GCC_VERSION
    TARGET_ABI
    INSTALL_PREFIX
    BUILD_ROOT
    HOST_ROOT
    TARGET_ROOT
    TARGET_TOOLS
    HOST_DEPS
    GCC_SOURCE
    GCC_SOURCE_ID
    BINUTILS_SOURCE
    BINUTILS_SOURCE_ID
    WORK_ROOT
    TARGET_THREADS
)
    if(NOT DEFINED ALPHA_${field} OR
       "${ALPHA_${field}}" STREQUAL "")
        message(FATAL_ERROR "Required: ALPHA_${field}")
    endif()
endforeach()

if(NOT ALPHA_BUILD_TRIPLE STREQUAL "x86_64-pc-linux-gnu" OR
   NOT ALPHA_HOST_TRIPLE STREQUAL "x86_64-w64-mingw32")
    message(FATAL_ERROR "Unsupported BUILD/HOST combination")
endif()

foreach(field IN ITEMS
    INSTALL_PREFIX
    BUILD_ROOT
    HOST_ROOT
    TARGET_ROOT
    TARGET_TOOLS
    HOST_DEPS
    GCC_SOURCE
    BINUTILS_SOURCE
    WORK_ROOT
)
    if(NOT IS_ABSOLUTE "${ALPHA_${field}}")
        message(FATAL_ERROR "Absolute path required: ALPHA_${field}")
    endif()
endforeach()

if(NOT ALPHA_BUILD_JOBS)
    alpha_toolchain_build_jobs(ALPHA_BUILD_JOBS
        MAX_JOBS 8
        MEMORY_PER_JOB 2048
    )
endif()

set(prefix "${ALPHA_INSTALL_PREFIX}")
set(work "${ALPHA_WORK_ROOT}")
set(target "${ALPHA_TARGET_TRIPLE}")

file(MAKE_DIRECTORY "${work}")

file(LOCK "${work}/pipeline.lock"
    GUARD PROCESS
    TIMEOUT 7200)

alpha_toolchain_build_kind(kind
    BUILD "${ALPHA_BUILD_TRIPLE}"
    HOST "${ALPHA_HOST_TRIPLE}"
    TARGET "${target}"
)

message(STATUS "===== Canadian GCC pipeline =====")
message(STATUS "BUILD: ${ALPHA_BUILD_TRIPLE}")
message(STATUS "HOST: ${ALPHA_HOST_TRIPLE}")
message(STATUS "TARGET: ${target}")
message(STATUS "KIND: ${kind}")
message(STATUS "VERSION: ${ALPHA_GCC_VERSION}")
message(STATUS "ABI: ${ALPHA_TARGET_ABI}")
message(STATUS "JOBS: ${ALPHA_BUILD_JOBS}")

# ------------------------------------------------------------
# Stage 1: Host dependencies
# ------------------------------------------------------------

set(dependency_args)

foreach(component IN ITEMS GMP MPFR MPC)
    if(ALPHA_${component}_SOURCE)
        list(APPEND dependency_args
            "${component}_SOURCE"
            "${ALPHA_${component}_SOURCE}")
    endif()
endforeach()

if(ALPHA_CANADIAN_LTO)

    if(ALPHA_ZSTD_SOURCE AND ALPHA_ZSTD_SOURCE_ID)

        list(APPEND dependency_args
            ZSTD_SOURCE "${ALPHA_ZSTD_SOURCE}"
            ZSTD_SOURCE_ID "${ALPHA_ZSTD_SOURCE_ID}"
        )

    endif()

endif()

alpha_canadian_prepare_host_dependencies(dependencies
    BUILD "${ALPHA_BUILD_TRIPLE}"
    HOST "${ALPHA_HOST_TRIPLE}"
    HOST_ROOT "${ALPHA_HOST_ROOT}"
    PREFIX "${ALPHA_HOST_DEPS}"
    WORK "${work}/host-dependencies"
    JOBS "${ALPHA_BUILD_JOBS}"
    ${dependency_args}
)

# ------------------------------------------------------------
# Stage 2: Build environment
# ------------------------------------------------------------

alpha_canadian_environment(environment
    BUILD "${ALPHA_BUILD_TRIPLE}"
    HOST "${ALPHA_HOST_TRIPLE}"
    TARGET "${target}"
    VERSION "${ALPHA_GCC_VERSION}"
    BUILD_ROOT "${ALPHA_BUILD_ROOT}"
    HOST_ROOT "${ALPHA_HOST_ROOT}"
    TARGET_ROOT "${ALPHA_TARGET_ROOT}"
    TARGET_TOOLS "${ALPHA_TARGET_TOOLS}"
    HOST_DEPS "${dependencies}"
)

# ------------------------------------------------------------
# Stage 3: Target sysroot and bootstrap headers
# ------------------------------------------------------------

set(sysroot_args)
set(runtime_args)

if(target MATCHES "-linux-gnu$")
    if(NOT IS_DIRECTORY "${ALPHA_TARGET_SYSROOT}/usr/include")
        message(FATAL_ERROR "Linux sysroot is required")
    endif()

    set(sysroot "${prefix}/${target}/sysroot")

    file(MAKE_DIRECTORY "${sysroot}")

    file(COPY "${ALPHA_TARGET_SYSROOT}/"
        DESTINATION "${sysroot}"
        USE_SOURCE_PERMISSIONS)

    list(APPEND sysroot_args SYSROOT "${sysroot}")

    list(APPEND runtime_args
        SYSROOT "${ALPHA_TARGET_SYSROOT}")
    if(ALPHA_TARGET_STDLIB)
        list(APPEND runtime_args STDLIB "${ALPHA_TARGET_STDLIB}")
    endif()

elseif(target MATCHES "-mingw32$")
    set(source_target "${ALPHA_TARGET_ROOT}/${target}")

    foreach(directory IN ITEMS include lib)
        alpha_canadian_copy_directory(
            "${source_target}/${directory}"
            "${prefix}/${target}/${directory}")

        alpha_canadian_copy_directory(
            "${source_target}/${directory}"
            "${prefix}/${directory}")
    endforeach()

elseif(target STREQUAL "mipsel-none-elf")
    foreach(field IN ITEMS PS1_STDLIB PS1_SDK)
        if(NOT IS_DIRECTORY "${ALPHA_${field}}")
            message(FATAL_ERROR "Required: ALPHA_${field}")
        endif()
    endforeach()

    list(APPEND runtime_args
        STDLIB "${ALPHA_PS1_STDLIB}"
        SDK "${ALPHA_PS1_SDK}")
else()
    message(FATAL_ERROR "Unsupported target: ${target}")
endif()

# ------------------------------------------------------------
# Stage 4: Windows-hosted Binutils
# ------------------------------------------------------------

alpha_canadian_build_binutils(
    BUILD "${ALPHA_BUILD_TRIPLE}"
    HOST "${ALPHA_HOST_TRIPLE}"
    TARGET "${target}"
    SOURCE "${ALPHA_BINUTILS_SOURCE}"
    SOURCE_ID "${ALPHA_BINUTILS_SOURCE_ID}"
    PREFIX "${prefix}"
    WORK "${work}/binutils"
    JOBS "${ALPHA_BUILD_JOBS}"
    ${sysroot_args}
    ENVIRONMENT ${environment}
)

# ------------------------------------------------------------
# Stage 5: Windows-hosted GCC
# ------------------------------------------------------------

alpha_canadian_build_compiler(
    BUILD "${ALPHA_BUILD_TRIPLE}"
    HOST "${ALPHA_HOST_TRIPLE}"
    TARGET "${target}"
    VERSION "${ALPHA_GCC_VERSION}"
    SOURCE "${ALPHA_GCC_SOURCE}"
    SOURCE_ID "${ALPHA_GCC_SOURCE_ID}"
    PREFIX "${prefix}"
    WORK "${work}/gcc"
    JOBS "${ALPHA_BUILD_JOBS}"
    HOST_DEPS "${dependencies}"
    TARGET_TOOLS "${ALPHA_TARGET_TOOLS}"
    THREADS "${ALPHA_TARGET_THREADS}"
    ${sysroot_args}
    ENVIRONMENT ${environment}
)

# ------------------------------------------------------------
# Stage 6: Target runtime
# ------------------------------------------------------------

alpha_canadian_install_runtime(
    TARGET "${target}"
    VERSION "${ALPHA_GCC_VERSION}"
    ABI "${ALPHA_TARGET_ABI}"
    PREFIX "${prefix}"
    SOURCE_ROOT "${ALPHA_TARGET_ROOT}"
    ${runtime_args}
)

# ------------------------------------------------------------
# Stage 7: Final validation
# ------------------------------------------------------------

if(ALPHA_BUILD_WINE_PREFIX)
    include("${CMAKE_CURRENT_LIST_DIR}/../../../../host-tools/Wine.cmake")
    alpha_prepare_wine("${ALPHA_BUILD_WINE_PREFIX}")
endif()
alpha_canadian_validate(
    "${prefix}" valid
    TARGET "${target}"
    VERSION "${ALPHA_GCC_VERSION}"
)

if(NOT valid)
    message(FATAL_ERROR
        "Canadian GCC failed final validation")
endif()

file(WRITE "${work}/ready.tmp"
    "${ALPHA_GCC_VERSION}\n${ALPHA_HOST_TRIPLE}\n${target}\n")

file(RENAME "${work}/ready.tmp" "${work}/ready")

message(STATUS "===== CANADIAN TOOLCHAIN READY =====")
message(STATUS "${prefix}")
