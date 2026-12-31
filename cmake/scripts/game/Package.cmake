cmake_minimum_required(VERSION 3.28)
if(NOT EXISTS "${BUILD}/cmake_install.cmake" OR NOT GAME MATCHES "^[a-zA-Z0-9_][a-zA-Z0-9_.+-]*$" OR
   NOT ARCH MATCHES "^[a-zA-Z0-9_.+-]+$" OR NOT SYSTEM MATCHES "^(Windows|Linux)$" OR
   NOT EXECUTABLE OR NOT CONFIG MATCHES "^[a-zA-Z0-9_.+-]*$")
    message(FATAL_ERROR "Use the <game>Package target of a configured desktop game.")
endif()

# Start with a new install, never the working copy with saves, logs or staged modules.
set(out "${BUILD}/dist")
string(RANDOM LENGTH 16 id)
set(stage "${out}/stage-${id}")
file(MAKE_DIRECTORY "${stage}")
unset(ENV{DESTDIR})
set(config_args)
if(CONFIG)
    set(config_args --config "${CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD}" ${config_args} --prefix "${stage}"
    OUTPUT_QUIET RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT EXISTS "${stage}/bin/${EXECUTABLE}")
    message(FATAL_ERROR "Game installation failed in ${stage}")
endif()

# Linux needs executable permissions and the relative SDL SONAME links.
string(TOLOWER "${SYSTEM}-${ARCH}" platform)
if(SYSTEM STREQUAL "Windows")
    set(ext zip)
    set(options cf --format=zip)
else()
    set(ext tar.gz)
    set(options czf --format=gnutar)
endif()
if(CONFIG)
    string(APPEND platform "-${CONFIG}")
endif()
set(archive "${GAME}-${platform}.${ext}")
file(RENAME "${stage}/bin" "${stage}/${GAME}")
list(POP_FRONT options mode)
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar "${mode}" "${archive}" ${options} -- "${GAME}"
    WORKING_DIRECTORY "${stage}" COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${stage}/${archive}" "${out}/${archive}")
file(REMOVE_RECURSE "${stage}")
message(STATUS "Game package: ${out}/${archive}")
