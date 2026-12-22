cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_LIST_DIR}/Capabilities.cmake")

foreach(field IN ITEMS
    ALPHA_PROBE_COMPILER
    ALPHA_PROBE_WORK
    ALPHA_PROBE_OUTPUT
)
    if(NOT DEFINED ${field} OR "${${field}}" STREQUAL "")
        message(FATAL_ERROR "Required: ${field}")
    endif()
endforeach()

set(args)

if(ALPHA_PROBE_LAUNCHER)
    list(APPEND args LAUNCHER ${ALPHA_PROBE_LAUNCHER})
endif()

if(ALPHA_PROBE_SYSROOT)
    list(APPEND args SYSROOT "${ALPHA_PROBE_SYSROOT}")
endif()

set(report "{}")

foreach(mode IN ITEMS SLIM FAT FAT-NOLTO)

    alpha_gcc_probe_lto(valid
        COMPILER "${ALPHA_PROBE_COMPILER}"
        WORK "${ALPHA_PROBE_WORK}/${mode}"
        MODE "${mode}"
        ${args}
    )

    if(valid)
        set(value true)
    else()
        set(value false)
    endif()

    string(JSON report SET "${report}" "${mode}" "${value}")

endforeach()

file(WRITE "${ALPHA_PROBE_OUTPUT}.tmp" "${report}\n")

file(RENAME
    "${ALPHA_PROBE_OUTPUT}.tmp"
    "${ALPHA_PROBE_OUTPUT}")

message(STATUS "GCC capability report: ${report}")
