cmake_minimum_required(VERSION 3.30)

include(
    "${CMAKE_CURRENT_LIST_DIR}/../../cmake/toolchains/Manifest.cmake")

if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Linux HOST required")
endif()

cmake_host_system_information(
    RESULT arch
    QUERY OS_PLATFORM)

set(work "${CMAKE_CURRENT_BINARY_DIR}/build/validation/host-abi")

file(MAKE_DIRECTORY "${work}")

function(check abi expected)

    set(manifest "${work}/manifest.json")

    file(WRITE "${manifest}"
        "{\"host\":{\"os\":\"Linux\",\"arch\":\"${arch}\",\"abi\":\"${abi}\"}}")

    alpha_manifest_matches_host("${manifest}" actual)

    if(expected AND NOT actual)
        message(FATAL_ERROR "Unexpected rejection: ${abi}")
    elseif(NOT expected AND actual)
        message(FATAL_ERROR "Unexpected acceptance: ${abi}")
    endif()

    message(STATUS "${abi}: PASS")

endfunction()

check("linux-glibc-2.17-x86_64" TRUE)
check("linux-glibc-2.35-x86_64" TRUE)
check("linux-glibc-999.0-x86_64" FALSE)
check("glibc-999.0-test" FALSE)
check("unknown-libc" FALSE)

message(STATUS "===== HOST ABI NEGATIVE TESTS: PASS =====")
