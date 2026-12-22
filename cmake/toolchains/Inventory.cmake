include_guard(GLOBAL)

function(alpha_toolchain_inventory root out)
    cmake_parse_arguments(
        PARSE_ARGV 2 I
        ""
        "TARGET;VERSION;HOST"
        ""
    )

    if(I_UNPARSED_ARGUMENTS OR I_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid inventory request")
    endif()

    foreach(field IN ITEMS TARGET VERSION HOST)
        if(NOT I_${field})
            message(FATAL_ERROR "Missing inventory field: ${field}")
        endif()
    endforeach()

    if(NOT IS_ABSOLUTE "${root}" OR
       NOT IS_DIRECTORY "${root}")
        message(FATAL_ERROR "Invalid toolchain root: ${root}")
    endif()

    set(launcher)
    set(suffix "")

    if(I_HOST STREQUAL "Windows")
        set(suffix ".exe")

        if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
            find_program(wine_tool NAMES wine wine64 REQUIRED)
            set(launcher "${wine_tool}")
        elseif(NOT CMAKE_HOST_WIN32)
            message(FATAL_ERROR "Unsupported inventory host")
        endif()

    elseif(NOT I_HOST STREQUAL CMAKE_HOST_SYSTEM_NAME)
        message(FATAL_ERROR "Unsupported compiler host")
    endif()

    set(cxx "")

    foreach(candidate IN ITEMS
        "${root}/bin/${I_TARGET}-g++${suffix}"
        "${root}/bin/g++${suffix}"
    )
        if(EXISTS "${candidate}")
            set(cxx "${candidate}")
            break()
        endif()
    endforeach()

    if(NOT cxx)
        message(FATAL_ERROR "C++ compiler missing: ${root}")
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}" -dumpmachine
        OUTPUT_VARIABLE target
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
        TIMEOUT 60
    )

    execute_process(
        COMMAND ${launcher} "${cxx}" -dumpfullversion
        OUTPUT_VARIABLE version
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
        TIMEOUT 60
    )

    if(NOT target STREQUAL I_TARGET)
        message(FATAL_ERROR "Unexpected target: ${target}")
    endif()

    if(NOT version VERSION_EQUAL I_VERSION)
        message(FATAL_ERROR "Unexpected version: ${version}")
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}" -v
        OUTPUT_VARIABLE output
        ERROR_VARIABLE configuration
        RESULT_VARIABLE status
        TIMEOUT 60
    )

    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Cannot read compiler configuration")
    endif()

    execute_process(
        COMMAND ${launcher} "${cxx}" -print-sysroot
        OUTPUT_VARIABLE sysroot
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
        TIMEOUT 60
    )

    string(REGEX MATCH
        "Thread model: ([^\r\n]+)"
        match "${configuration}")

    set(threads "${CMAKE_MATCH_1}")

    file(SHA256 "${cxx}" compiler_hash)

    set(report
        "root=${root}\n"
        "host=${I_HOST}\n"
        "target=${target}\n"
        "version=${version}\n"
        "threads=${threads}\n"
        "compiler=${cxx}\n"
        "compiler_sha256=${compiler_hash}\n"
        "sysroot=${sysroot}\n"
    )

    string(JOIN "" report ${report})

    foreach(library IN ITEMS
        libgcc.a
        libgcc_eh.a
        libstdc++.a
        libsupc++.a
        libatomic_asneeded.a
        libatomic_asneeded.so
        crtbegin.o
        crtend.o
    )
        execute_process(
            COMMAND ${launcher} "${cxx}"
                "-print-file-name=${library}"
            OUTPUT_VARIABLE path
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE status
            TIMEOUT 60
        )

        if(status STREQUAL "0")
            string(APPEND report "${library}=${path}\n")
        else()
            string(APPEND report "${library}=ERROR\n")
        endif()
    endforeach()

    string(APPEND report
        "\n===== Compiler configuration =====\n"
        "${configuration}\n"
    )

    set(${out} "${report}" PARENT_SCOPE)
endfunction()
