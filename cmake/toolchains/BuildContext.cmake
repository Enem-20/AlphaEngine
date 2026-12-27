include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Parallel.cmake")

function(alpha_toolchain_build_kind out)
    cmake_parse_arguments(
        PARSE_ARGV 1 B
        ""
        "BUILD;HOST;TARGET"
        ""
    )

    if(B_UNPARSED_ARGUMENTS OR B_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid build context arguments")
    endif()

    foreach(field IN ITEMS BUILD HOST TARGET)
        if(NOT B_${field})
            message(FATAL_ERROR
                "Missing build context field: ${field}")
        endif()
    endforeach()

    if(B_BUILD STREQUAL B_HOST)
        if(B_HOST STREQUAL B_TARGET)
            set(kind NATIVE)
        else()
            set(kind CROSS)
        endif()
    elseif(B_HOST STREQUAL B_TARGET)
        set(kind CROSS_BUILT_NATIVE)
    else()
        set(kind CANADIAN)
    endif()

    set(${out} "${kind}" PARENT_SCOPE)
endfunction()

function(alpha_toolchain_build_jobs out)
    cmake_parse_arguments(
        PARSE_ARGV 1 J
        ""
        "MAX_JOBS;MEMORY_PER_JOB"
        ""
    )

    if(J_UNPARSED_ARGUMENTS OR J_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid job configuration")
    endif()

    if(NOT DEFINED J_MAX_JOBS)
        set(J_MAX_JOBS 12)
    endif()

    if(NOT DEFINED J_MEMORY_PER_JOB)
        set(J_MEMORY_PER_JOB 2048)
    endif()

    foreach(field IN ITEMS MAX_JOBS MEMORY_PER_JOB)
        if(NOT J_${field} MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR "Invalid ${field}: ${J_${field}}")
        endif()
    endforeach()

    alpha_tool_jobs(jobs "${J_MEMORY_PER_JOB}")
    if(jobs GREATER J_MAX_JOBS)
        set(jobs "${J_MAX_JOBS}")
    endif()

    set(${out} "${jobs}" PARENT_SCOPE)
endfunction()
