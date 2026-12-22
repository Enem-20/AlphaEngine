include_guard(GLOBAL)

function(alpha_canadian_build_binutils)
    cmake_parse_arguments(
        PARSE_ARGV 0 B
        ""
        "BUILD;HOST;TARGET;SOURCE;PREFIX;WORK;JOBS;SYSROOT;SOURCE_ID"
        "ENVIRONMENT"
    )

    if(B_UNPARSED_ARGUMENTS OR B_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Binutils request")
    endif()

    foreach(field IN ITEMS
        BUILD HOST TARGET SOURCE PREFIX WORK JOBS SOURCE_ID
    )
        if(NOT B_${field})
            message(FATAL_ERROR "Missing Binutils field: ${field}")
        endif()
    endforeach()

    if(NOT B_JOBS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid Binutils job count")
    endif()

    if(NOT EXISTS "${B_SOURCE}/configure")
        message(FATAL_ERROR "Missing Binutils configure")
    endif()

    find_program(shell NAMES bash REQUIRED)
    find_program(make_tool NAMES gmake make REQUIRED)
    find_program(file_tool NAMES file REQUIRED)

    file(MAKE_DIRECTORY "${B_WORK}" "${B_PREFIX}")

    file(LOCK "${B_WORK}/lock"
        GUARD FUNCTION
        TIMEOUT 7200
    )

    string(SHA256 key
        "binutils-v2|lto=${ALPHA_CANADIAN_LTO}|${B_BUILD}|${B_HOST}|${B_TARGET}|${B_SOURCE}|${B_SOURCE_ID}|${B_PREFIX}|${B_SYSROOT}|${B_ENVIRONMENT}")

    if(EXISTS "${B_WORK}/key")
        file(READ "${B_WORK}/key" previous)

        if(NOT previous STREQUAL key)
            message(FATAL_ERROR
                "Binutils configuration changed. Use a new work directory.")
        endif()
    else()
        file(WRITE "${B_WORK}/key" "${key}")
    endif()

    set(configure_args
        "--build=${B_BUILD}"
        "--host=${B_HOST}"
        "--target=${B_TARGET}"
        "--prefix=${B_PREFIX}"
        --disable-nls
        --disable-werror
        --disable-gdb
        --disable-gdbserver
        --disable-sim
        --disable-gprofng
        --disable-gold
        --disable-shared
        --without-guile
        --without-python
        --without-zstd
        --with-system-zlib=no
    )

    if(ALPHA_CANADIAN_LTO)
        list(APPEND configure_args --enable-plugins)
    endif()

    if(B_SYSROOT)
        list(APPEND configure_args
            "--with-sysroot=${B_SYSROOT}")
    endif()

    if(NOT EXISTS "${B_WORK}/configured")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${B_ENVIRONMENT}
                "${shell}" "${B_SOURCE}/configure"
                ${configure_args}
            WORKING_DIRECTORY "${B_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        file(WRITE "${B_WORK}/configured" "${key}")
    endif()

    if(NOT EXISTS "${B_WORK}/installed")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${B_ENVIRONMENT}
                "${make_tool}" "-j${B_JOBS}"
            WORKING_DIRECTORY "${B_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${B_ENVIRONMENT}
                "${make_tool}" install
            WORKING_DIRECTORY "${B_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )
    endif()

    set(tools
        as ld ld.bfd ar nm ranlib
        objcopy objdump readelf strip
        size strings addr2line c++filt
    )

    if(B_TARGET MATCHES "-mingw32$")
        list(APPEND tools windres dlltool)
    endif()

    file(MAKE_DIRECTORY "${B_PREFIX}/${B_TARGET}/bin")

    foreach(tool IN LISTS tools)
        set(source "")

        foreach(candidate IN ITEMS
            "${B_PREFIX}/bin/${B_TARGET}-${tool}.exe"
            "${B_PREFIX}/bin/${tool}.exe"
            "${B_PREFIX}/${B_TARGET}/bin/${tool}.exe"
        )
            if(EXISTS "${candidate}")
                set(source "${candidate}")
                break()
            endif()
        endforeach()

        if(NOT source)
            message(FATAL_ERROR
                "Missing Windows Binutils component: ${tool}")
        endif()

        execute_process(
            COMMAND "${file_tool}" -b "${source}"
            OUTPUT_VARIABLE description
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(NOT description MATCHES "PE32[+] executable.*x86-64")
            message(FATAL_ERROR
                "Invalid Windows host binary: ${source}\n${description}")
        endif()

        foreach(destination IN ITEMS
            "${B_PREFIX}/bin/${B_TARGET}-${tool}.exe"
            "${B_PREFIX}/${B_TARGET}/bin/${tool}.exe"
        )
            if(NOT source STREQUAL destination)
                file(REAL_PATH "${source}" source_real)
                set(destination_real "")
                if(EXISTS "${destination}")
                    file(REAL_PATH "${destination}" destination_real)
                endif()

                if(NOT source_real STREQUAL destination_real)
                    file(COPY_FILE
                        "${source}" "${destination}"
                        ONLY_IF_DIFFERENT)
                endif()
            endif()
        endforeach()
    endforeach()

    file(WRITE "${B_WORK}/installed" "${key}")

    message(STATUS
        "Canadian Binutils ready: ${B_HOST} -> ${B_TARGET}")
endfunction()
