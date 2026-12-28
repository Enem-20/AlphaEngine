cmake_minimum_required(VERSION 3.28)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/ToolchainSetup.cmake")

string(RANDOM LENGTH 12 token)
set(work "${CMAKE_CURRENT_BINARY_DIR}/apt-${token}")
file(MAKE_DIRECTORY "${work}")
set(ENV{PATH} "${work}:$ENV{PATH}")
set(DPKG_QUERY_EXECUTABLE "${work}/dpkg-query")
set(APT_GET_EXECUTABLE "${work}/apt-get")
file(WRITE "${work}/dpkg" "#!/bin/sh\necho amd64\n")
file(WRITE "${DPKG_QUERY_EXECUTABLE}" [=[#!/bin/sh
printf 'libstdc++6\tamd64\tinstalled\tok\t\n'
printf 'libstdc++6\ti386\tinstalled\tok\t\n'
printf 'pkgconf\tamd64\tinstalled\tok\tother, pkg-config (= 1.0)\n'
printf 'certs\tall\tinstalled\tok\t\n'
printf 'foreign\ti386\tinstalled\tok\t\n'
printf 'broken\tamd64\tinstalled\treinstreq\t\n'
printf 'partial\tamd64\tunpacked\tok\t\n'
]=])
file(WRITE "${APT_GET_EXECUTABLE}" "#!/bin/sh\necho \"$*\" >> '${work}/calls'\n")
file(CHMOD "${work}/dpkg" "${DPKG_QUERY_EXECUTABLE}" "${APT_GET_EXECUTABLE}"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

function(alpha_get_privilege_command out)
    file(APPEND "${work}/calls" "elevate\n")
    set(${out} "" PARENT_SCOPE)
endfunction()

set(ready libstdc++6 pkg-config certs)
alpha_apt_dependencies(${ready})
alpha_apt_dependencies(${ready})
if(EXISTS "${work}/calls")
    message(FATAL_ERROR "Already installed packages requested privileges")
endif()
alpha_apt_dependencies(${ready} foreign partial broken missing missing)
file(READ "${work}/calls" calls)
if(NOT calls STREQUAL "elevate\nupdate\ninstall -y --no-remove --no-install-recommends foreign partial broken missing\n")
    message(FATAL_ERROR "Unexpected APT commands: ${calls}")
endif()
file(REMOVE_RECURSE "${work}")
