include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Environment.cmake")

function(alpha_canadian_validate_zstd prefix host_root host out)

    set(${out} FALSE PARENT_SCOPE)

    foreach(path IN ITEMS
        include/zstd.h
        lib/libzstd.a
    )
        if(NOT EXISTS "${prefix}/${path}")
            return()
        endif()
    endforeach()

    alpha_canadian_find_tool(
        cc "${host_root}" "${host}" gcc)

    string(RANDOM LENGTH 16 token)

    set(work
        "${CMAKE_CURRENT_BINARY_DIR}/alpha-zstd-probe-${token}")

    file(MAKE_DIRECTORY "${work}")

    file(WRITE "${work}/probe.c" [=[
#include <zstd.h>

#if ZSTD_VERSION_NUMBER != 10507
#error Unexpected Zstd version
#endif

int main(void)
{
    const char source[] = "AlphaEngine";
    char compressed[128];
    char restored[128];

    size_t size = ZSTD_compress(
        compressed,
        sizeof(compressed),
        source,
        sizeof(source),
        3
    );

    if (ZSTD_isError(size))
        return 1;

    size_t restored_size = ZSTD_decompress(
        restored,
        sizeof(restored),
        compressed,
        size
    );

    if (ZSTD_isError(restored_size))
        return 2;

    return restored_size == sizeof(source) ? 0 : 3;
}
]=])

    execute_process(
        COMMAND "${cc}"
            -O2
            -fno-lto
            "-I${prefix}/include"
            "${work}/probe.c"
            "${prefix}/lib/libzstd.a"
            -static
            -o "${work}/probe.exe"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
        TIMEOUT 120
    )

    if(NOT status STREQUAL "0")

        message(STATUS
            "Zstd HOST validation failed: ${errors}")

        file(REMOVE_RECURSE "${work}")
        return()

    endif()

    file(REMOVE_RECURSE "${work}")

    set(${out} TRUE PARENT_SCOPE)

endfunction()

function(alpha_canadian_prepare_zstd)

    cmake_parse_arguments(
        PARSE_ARGV 0 Z
        ""
        "HOST;HOST_ROOT;PREFIX;WORK;JOBS;SOURCE;SOURCE_ID"
        ""
    )

    if(Z_UNPARSED_ARGUMENTS OR Z_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Zstd request")
    endif()

    foreach(field IN ITEMS
        HOST HOST_ROOT PREFIX WORK JOBS
    )
        if(NOT Z_${field})
            message(FATAL_ERROR
                "Missing Zstd field: ${field}")
        endif()
    endforeach()

    if(NOT Z_JOBS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid Zstd job count")
    endif()

    foreach(field IN ITEMS HOST_ROOT PREFIX WORK)
        if(NOT IS_ABSOLUTE "${Z_${field}}")
            message(FATAL_ERROR
                "Absolute Zstd path required: ${field}")
        endif()
    endforeach()

    file(MAKE_DIRECTORY "${Z_WORK}")

    file(LOCK "${Z_WORK}/lock"
        GUARD FUNCTION
        TIMEOUT 7200
    )

    alpha_canadian_validate_zstd(
        "${Z_PREFIX}"
        "${Z_HOST_ROOT}"
        "${Z_HOST}"
        valid
    )

    if(valid)
        message(STATUS
            "Reusing Windows HOST Zstd 1.5.7: ${Z_PREFIX}")
        return()
    endif()

    if(NOT Z_SOURCE OR NOT Z_SOURCE_ID)
        message(FATAL_ERROR
            "Zstd source and revision are required. "
            "Set ALPHA_ZSTD_SOURCE and ALPHA_ZSTD_SOURCE_ID.")
    endif()

    if(NOT EXISTS "${Z_SOURCE}/build/cmake/CMakeLists.txt")
        message(FATAL_ERROR
            "Invalid Zstd source: ${Z_SOURCE}")
    endif()

    find_program(git_tool NAMES git REQUIRED)

    execute_process(
        COMMAND "${git_tool}"
            -C "${Z_SOURCE}" rev-parse HEAD
        OUTPUT_VARIABLE actual_revision
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(NOT actual_revision STREQUAL Z_SOURCE_ID)
        message(FATAL_ERROR "Zstd source revision mismatch")
    endif()

    execute_process(
        COMMAND "${git_tool}"
            -C "${Z_SOURCE}" status --porcelain
        OUTPUT_VARIABLE dirty
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(dirty)
        message(FATAL_ERROR "Modified Zstd source tree")
    endif()

    foreach(tool IN ITEMS gcc g++ ar ranlib)

        alpha_canadian_find_tool(
            executable
            "${Z_HOST_ROOT}"
            "${Z_HOST}"
            "${tool}"
        )

        if(tool STREQUAL "gcc")
            set(cc "${executable}")
        elseif(tool STREQUAL "g++")
            set(cxx "${executable}")
        else()
            set(${tool} "${executable}")
        endif()

    endforeach()

    file(SHA256 "${cc}" compiler_hash)
    file(SHA256 "${CMAKE_CURRENT_FUNCTION_LIST_FILE}" recipe_hash)

    string(SHA256 key
        "zstd-v1|${Z_SOURCE_ID}|${Z_HOST}|${compiler_hash}|${recipe_hash}|${Z_PREFIX}")

    set(build "${Z_WORK}/${key}")

    file(MAKE_DIRECTORY "${build}")

    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            -S "${Z_SOURCE}/build/cmake"
            -B "${build}"
            -G Ninja
            -DCMAKE_SYSTEM_NAME=Windows
            -DCMAKE_SYSTEM_PROCESSOR=x86_64
            "-DCMAKE_C_COMPILER=${cc}"
            "-DCMAKE_CXX_COMPILER=${cxx}"
            "-DCMAKE_AR=${ar}"
            "-DCMAKE_RANLIB=${ranlib}"
            -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_INSTALL_PREFIX=${Z_PREFIX}"
            -DCMAKE_INSTALL_LIBDIR=lib
            "-DCMAKE_C_FLAGS=-O2 -fno-lto"
            -DZSTD_BUILD_SHARED=OFF
            -DZSTD_BUILD_STATIC=ON
            -DZSTD_BUILD_PROGRAMS=OFF
            -DZSTD_BUILD_TESTS=OFF
            -DZSTD_BUILD_CONTRIB=OFF
            -DZSTD_MULTITHREAD_SUPPORT=OFF
        COMMAND_ERROR_IS_FATAL ANY
    )

    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            --build "${build}"
            --parallel "${Z_JOBS}"
        COMMAND_ERROR_IS_FATAL ANY
    )

    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            --install "${build}"
        COMMAND_ERROR_IS_FATAL ANY
    )

    alpha_canadian_validate_zstd(
        "${Z_PREFIX}"
        "${Z_HOST_ROOT}"
        "${Z_HOST}"
        valid
    )

    if(NOT valid)
        message(FATAL_ERROR
            "Windows HOST Zstd failed validation")
    endif()

    file(WRITE "${build}/ready" "${key}\n")

    message(STATUS
        "Windows HOST Zstd 1.5.7 ready: ${Z_PREFIX}")

endfunction()
