cmake_minimum_required(VERSION 3.28)
# Standalone Linux installation used both for the SDK and as BUILD compiler
# when constructing Windows-hosted packages.
include("${CMAKE_CURRENT_LIST_DIR}/../../../ToolchainSetup.cmake")
if(NOT CMAKE_HOST_LINUX OR NOT IS_ABSOLUTE "${PREFIX}" OR NOT IS_ABSOLUTE "${SOURCE}")
    message(FATAL_ERROR "Expected a Linux build with absolute PREFIX and SOURCE")
endif()
set(ALPHA_GCC_INSTALL_DIR "${PREFIX}")
set(ALPHA_GCC_BUILD_DIR "${PREFIX}.gcc")
set(ALPHA_GCC_SOURCE_DIR "${SOURCE}/gcc")
if(ALPHA_TARGET_TRIPLE)
    execute_process(COMMAND sh "${ALPHA_GCC_SOURCE_DIR}/config.guess"
        OUTPUT_VARIABLE native_triple OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT native_triple STREQUAL ALPHA_TARGET_TRIPLE)
        message(FATAL_ERROR "Native GCC would target ${native_triple}, requested ${ALPHA_TARGET_TRIPLE}")
    endif()
endif()
file(MAKE_DIRECTORY "${PREFIX}" "${ALPHA_GCC_BUILD_DIR}" "${PREFIX}.binutils")
alpha_get_build_jobs(jobs)
find_program(make NAMES gmake make REQUIRED)
if(NOT EXISTS "${PREFIX}.binutils/Makefile")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "CFLAGS=-O2 -g0" "CXXFLAGS=-O2 -g0"
        bash "${SOURCE}/binutils/configure" "--prefix=${PREFIX}" --enable-plugins
        --disable-gdb --disable-gdbserver --disable-sim --disable-gprofng --without-guile
        --without-python --disable-werror --disable-nls
        WORKING_DIRECTORY "${PREFIX}.binutils" COMMAND_ERROR_IS_FATAL ANY)
endif()
foreach(step IN ITEMS all install)
    execute_process(COMMAND "${make}" "-j${jobs}" "${step}"
        WORKING_DIRECTORY "${PREFIX}.binutils" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
set(ENV{PATH} "${PREFIX}/bin:$ENV{PATH}")
alpha_linux_configure()
alpha_linux_build()
alpha_linux_install()
