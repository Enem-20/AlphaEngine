include_guard(GLOBAL)

function(alpha_canadian_find_tool out root triple tool)
    foreach(candidate IN ITEMS
        "${root}/bin/${triple}-${tool}"
        "${root}/bin/${tool}"
        "${root}/${triple}/bin/${tool}"
    )
        if(EXISTS "${candidate}" AND
           NOT IS_DIRECTORY "${candidate}")
            set(${out} "${candidate}" PARENT_SCOPE)
            return()
        endif()
    endforeach()

    message(FATAL_ERROR
        "Missing Canadian Cross tool: ${tool}\n"
        "Root: ${root}\n"
        "Triple: ${triple}")
endfunction()

function(alpha_canadian_check_compiler compiler triple version)
    execute_process(
        COMMAND "${compiler}" -dumpmachine
        OUTPUT_VARIABLE actual_triple
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    execute_process(
        COMMAND "${compiler}" -dumpfullversion
        OUTPUT_VARIABLE actual_version
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(NOT actual_triple STREQUAL triple)
        message(FATAL_ERROR
            "Compiler target mismatch: ${compiler}\n"
            "Expected: ${triple}\n"
            "Actual: ${actual_triple}")
    endif()

    if(NOT actual_version VERSION_EQUAL version)
        message(FATAL_ERROR
            "Compiler version mismatch: ${compiler}\n"
            "Expected: ${version}\n"
            "Actual: ${actual_version}")
    endif()
endfunction()

function(alpha_canadian_environment out)
    cmake_parse_arguments(
        PARSE_ARGV 1 E
        ""
        "BUILD;HOST;TARGET;VERSION;BUILD_ROOT;HOST_ROOT;TARGET_ROOT;TARGET_TOOLS;HOST_DEPS"
        ""
    )

    if(E_UNPARSED_ARGUMENTS OR E_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Canadian environment request")
    endif()

    foreach(field IN ITEMS
        BUILD HOST TARGET VERSION
        BUILD_ROOT HOST_ROOT TARGET_ROOT
        TARGET_TOOLS HOST_DEPS
    )
        if(NOT E_${field})
            message(FATAL_ERROR "Missing Canadian field: ${field}")
        endif()
    endforeach()

    if(E_BUILD STREQUAL E_HOST)
        message(FATAL_ERROR
            "Canadian recipe requires different BUILD and HOST")
    endif()

    foreach(field IN ITEMS
        BUILD_ROOT HOST_ROOT TARGET_ROOT
        TARGET_TOOLS HOST_DEPS
    )
        if(NOT IS_ABSOLUTE "${E_${field}}" OR
           NOT IS_DIRECTORY "${E_${field}}")
            message(FATAL_ERROR
                "Invalid Canadian directory: ${field}=${E_${field}}")
        endif()
    endforeach()

    alpha_canadian_find_tool(
        build_cc "${E_BUILD_ROOT}" "${E_BUILD}" gcc)

    alpha_canadian_find_tool(
        build_cxx "${E_BUILD_ROOT}" "${E_BUILD}" g++)

    alpha_canadian_find_tool(
        host_cc "${E_HOST_ROOT}" "${E_HOST}" gcc)

    alpha_canadian_find_tool(
        host_cxx "${E_HOST_ROOT}" "${E_HOST}" g++)

    alpha_canadian_find_tool(
        target_cc "${E_TARGET_ROOT}" "${E_TARGET}" gcc)

    alpha_canadian_find_tool(
        target_cxx "${E_TARGET_ROOT}" "${E_TARGET}" g++)

    alpha_canadian_check_compiler(
        "${build_cc}" "${E_BUILD}" "${E_VERSION}")

    alpha_canadian_check_compiler(
        "${build_cxx}" "${E_BUILD}" "${E_VERSION}")

    alpha_canadian_check_compiler(
        "${host_cc}" "${E_HOST}" "${E_VERSION}")

    alpha_canadian_check_compiler(
        "${host_cxx}" "${E_HOST}" "${E_VERSION}")

    alpha_canadian_check_compiler(
        "${target_cc}" "${E_TARGET}" "${E_VERSION}")

    alpha_canadian_check_compiler(
        "${target_cxx}" "${E_TARGET}" "${E_VERSION}")

    set(environment
        "CC_FOR_BUILD=${build_cc}"
        "CXX_FOR_BUILD=${build_cxx}"
        "CC=${host_cc}"
        "CXX=${host_cxx}"
        "CC_FOR_TARGET=${target_cc}"
        "CXX_FOR_TARGET=${target_cxx}"
        "CFLAGS_FOR_BUILD=-O2 -std=gnu17"
        "CXXFLAGS_FOR_BUILD=-O2"
        "LDFLAGS_FOR_BUILD="
        "CFLAGS=-O2 -std=gnu17 -g0"
        "CXXFLAGS=-O2 -g0"
        "LDFLAGS=-static -static-libgcc -static-libstdc++"
        "PKG_CONFIG_LIBDIR=${E_HOST_DEPS}/lib/pkgconfig"
        "PKG_CONFIG_PATH="
    )

    foreach(tool IN ITEMS ar as ld nm ranlib)
        string(TOUPPER "${tool}" variable)

        unset(build_tool)
        unset(build_tool CACHE)

        find_program(build_tool
            NAMES "${tool}"
            NO_CACHE
            REQUIRED
        )

        list(APPEND environment
            "${variable}_FOR_BUILD=${build_tool}")

        alpha_canadian_find_tool(
            host_tool "${E_HOST_ROOT}" "${E_HOST}" "${tool}")

        list(APPEND environment
            "${variable}=${host_tool}")

        alpha_canadian_find_tool(
            target_tool "${E_TARGET_TOOLS}" "${E_TARGET}" "${tool}")

        list(APPEND environment
            "${variable}_FOR_TARGET=${target_tool}")
    endforeach()

    foreach(tool IN ITEMS objdump readelf)
        string(TOUPPER "${tool}" variable)

        alpha_canadian_find_tool(
            target_tool "${E_TARGET_TOOLS}" "${E_TARGET}" "${tool}")

        list(APPEND environment
            "${variable}_FOR_TARGET=${target_tool}")
    endforeach()

    alpha_canadian_find_tool(
        windres "${E_HOST_ROOT}" "${E_HOST}" windres)

    list(APPEND environment "WINDRES=${windres}")

    set(path
        "${E_TARGET_TOOLS}/bin:${E_TARGET_ROOT}/bin:${E_HOST_ROOT}/bin:${E_BUILD_ROOT}/bin:$ENV{PATH}")

    list(APPEND environment "PATH=${path}")

    set(library_path "${E_BUILD_ROOT}/lib64")

    if(NOT "$ENV{LD_LIBRARY_PATH}" STREQUAL "")
        string(APPEND library_path ":$ENV{LD_LIBRARY_PATH}")
    endif()

    list(APPEND environment
        "LD_LIBRARY_PATH=${library_path}")

    set(${out} "${environment}" PARENT_SCOPE)
endfunction()
