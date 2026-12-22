include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Environment.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Zstd.cmake")

function(alpha_canadian_validate_host_dependencies prefix host_root host out)
    set(${out} FALSE PARENT_SCOPE)

    foreach(header IN ITEMS gmp.h mpfr.h mpc.h)
        if(NOT EXISTS "${prefix}/include/${header}")
            return()
        endif()
    endforeach()

    foreach(library IN ITEMS gmp mpfr mpc)
        if(NOT EXISTS "${prefix}/lib/lib${library}.a")
            return()
        endif()
    endforeach()

    alpha_canadian_find_tool(cc "${host_root}" "${host}" gcc)

    string(RANDOM LENGTH 16 token)

    set(work
        "${CMAKE_CURRENT_BINARY_DIR}/alpha-host-deps-${token}")

    file(MAKE_DIRECTORY "${work}")

    file(WRITE "${work}/probe.c" [=[
#include <gmp.h>
#include <mpfr.h>
#include <mpc.h>

int main(void)
{
    mpz_t integer;
    mpfr_t real;
    mpc_t complex;

    mpz_init_set_ui(integer, 42);
    mpfr_init2(real, 128);
    mpc_init2(complex, 128);

    mpfr_set_z(real, integer, MPFR_RNDN);
    mpc_set_fr(complex, real, MPC_RNDNN);

    mpc_clear(complex);
    mpfr_clear(real);
    mpz_clear(integer);

    return 0;
}
]=])

    execute_process(
        COMMAND "${cc}"
            -std=gnu17
            "-I${prefix}/include"
            "${work}/probe.c"
            "${prefix}/lib/libmpc.a"
            "${prefix}/lib/libmpfr.a"
            "${prefix}/lib/libgmp.a"
            -static
            -o "${work}/probe.exe"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
    )

    file(REMOVE_RECURSE "${work}")

    if(status STREQUAL "0")
        set(${out} TRUE PARENT_SCOPE)
    else()
        message(STATUS
            "Host dependency validation failed: ${errors}")
    endif()
endfunction()

function(alpha_canadian_prepare_host_dependencies out)
    cmake_parse_arguments(
        PARSE_ARGV 1 D
        ""
        "BUILD;HOST;HOST_ROOT;PREFIX;WORK;JOBS;GMP_SOURCE;MPFR_SOURCE;MPC_SOURCE;ZSTD_SOURCE;ZSTD_SOURCE_ID"
        ""
    )

    if(D_UNPARSED_ARGUMENTS OR D_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid host dependency request")
    endif()

    foreach(field IN ITEMS
        BUILD HOST HOST_ROOT PREFIX WORK JOBS
    )
        if(NOT D_${field})
            message(FATAL_ERROR
                "Missing host dependency field: ${field}")
        endif()
    endforeach()

    if(NOT D_JOBS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid dependency job count")
    endif()

    if(NOT IS_ABSOLUTE "${D_PREFIX}" OR
       NOT IS_ABSOLUTE "${D_WORK}")
        message(FATAL_ERROR "Absolute paths required")
    endif()

    file(MAKE_DIRECTORY "${D_WORK}")

    file(LOCK "${D_WORK}/lock"
        GUARD FUNCTION
        TIMEOUT 7200)

    alpha_canadian_validate_host_dependencies(
        "${D_PREFIX}" "${D_HOST_ROOT}" "${D_HOST}" valid)

    if(valid)

        if(ALPHA_CANADIAN_LTO)

            set(zstd_args)

            if(D_ZSTD_SOURCE AND D_ZSTD_SOURCE_ID)
                list(APPEND zstd_args
                    SOURCE "${D_ZSTD_SOURCE}"
                    SOURCE_ID "${D_ZSTD_SOURCE_ID}")
            endif()

            alpha_canadian_prepare_zstd(
                HOST "${D_HOST}"
                HOST_ROOT "${D_HOST_ROOT}"
                PREFIX "${D_PREFIX}"
                WORK "${D_PREFIX}.zstd-build"
                JOBS "${D_JOBS}"
                ${zstd_args}
            )

        endif()

        message(STATUS
            "Reusing host dependencies: ${D_PREFIX}")

        set(${out} "${D_PREFIX}" PARENT_SCOPE)
        return()
    endif()

    foreach(component IN ITEMS GMP MPFR MPC)
        if(NOT EXISTS "${D_${component}_SOURCE}/configure")
            message(FATAL_ERROR
                "Missing ${component} source directory")
        endif()
    endforeach()

    find_program(shell NAMES bash REQUIRED)
    find_program(make_tool NAMES gmake make REQUIRED)
    find_program(build_cc NAMES gcc REQUIRED)

    set(environment
        "CC_FOR_BUILD=${build_cc}"
        "CFLAGS=-O2 -std=gnu17"
        "CXXFLAGS=-O2 -std=gnu++17"
        "LDFLAGS=-static -static-libgcc"
        "ABI=64"
        "PKG_CONFIG_PATH="
        "PKG_CONFIG_LIBDIR=${D_PREFIX}/lib/pkgconfig"
    )

    foreach(tool IN ITEMS gcc g++ ar ranlib nm)
        alpha_canadian_find_tool(
            executable "${D_HOST_ROOT}" "${D_HOST}" "${tool}")

        if(tool STREQUAL "gcc")
            set(variable CC)
        elseif(tool STREQUAL "g++")
            set(variable CXX)
        else()
            string(TOUPPER "${tool}" variable)
        endif()

        list(APPEND environment "${variable}=${executable}")
    endforeach()

    list(APPEND environment
        "PATH=${D_HOST_ROOT}/bin:$ENV{PATH}")

    file(MAKE_DIRECTORY "${D_PREFIX}")

    foreach(component IN ITEMS GMP MPFR MPC)
        string(TOLOWER "${component}" name)

        set(work "${D_WORK}/${name}")

        file(MAKE_DIRECTORY "${work}")

        set(args
            "--build=${D_BUILD}"
            "--host=${D_HOST}"
            "--prefix=${D_PREFIX}"
            --disable-shared
            --enable-static
        )

        if(component STREQUAL "GMP")
            list(APPEND args --disable-assembly)
        elseif(component STREQUAL "MPFR")
            list(APPEND args "--with-gmp=${D_PREFIX}")
        elseif(component STREQUAL "MPC")
            list(APPEND args
                "--with-gmp=${D_PREFIX}"
                "--with-mpfr=${D_PREFIX}")
        endif()

        file(SHA256
            "${D_${component}_SOURCE}/configure"
            configure_hash)

        string(SHA256 key
            "${configure_hash}|${args}|${environment}")

        if(EXISTS "${work}/key")
            file(READ "${work}/key" previous)

            if(NOT previous STREQUAL key)
                message(FATAL_ERROR
                    "${component} configuration changed")
            endif()
        else()
            file(WRITE "${work}/key" "${key}")
        endif()

        if(NOT EXISTS "${work}/configured")
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${environment}
                    "${shell}"
                    "${D_${component}_SOURCE}/configure"
                    ${args}
                WORKING_DIRECTORY "${work}"
                COMMAND_ERROR_IS_FATAL ANY
            )

            file(WRITE "${work}/configured" "${key}")
        endif()

        if(NOT EXISTS "${work}/installed" OR
           NOT EXISTS "${D_PREFIX}/lib/lib${name}.a")

            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${environment}
                    "${make_tool}" "-j${D_JOBS}"
                WORKING_DIRECTORY "${work}"
                COMMAND_ERROR_IS_FATAL ANY
            )

            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${environment}
                    "${make_tool}" install
                WORKING_DIRECTORY "${work}"
                COMMAND_ERROR_IS_FATAL ANY
            )

            file(WRITE "${work}/installed" "${key}")
        endif()
    endforeach()

    alpha_canadian_validate_host_dependencies(
        "${D_PREFIX}" "${D_HOST_ROOT}" "${D_HOST}" valid)

    if(NOT valid)
        message(FATAL_ERROR
            "Canadian host dependencies failed validation")
    endif()

    if(ALPHA_CANADIAN_LTO)

        set(zstd_args)

        if(D_ZSTD_SOURCE AND D_ZSTD_SOURCE_ID)
            list(APPEND zstd_args
                SOURCE "${D_ZSTD_SOURCE}"
                SOURCE_ID "${D_ZSTD_SOURCE_ID}")
        endif()

        alpha_canadian_prepare_zstd(
            HOST "${D_HOST}"
            HOST_ROOT "${D_HOST_ROOT}"
            PREFIX "${D_PREFIX}"
            WORK "${D_PREFIX}.zstd-build"
            JOBS "${D_JOBS}"
            ${zstd_args}
        )

    endif()

    set(${out} "${D_PREFIX}" PARENT_SCOPE)
endfunction()
