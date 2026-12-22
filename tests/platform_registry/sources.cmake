cmake_minimum_required(VERSION 3.28...3.30)
set(modules "${CMAKE_CURRENT_LIST_DIR}/../../cmake")
include("${modules}/platforms/ProjectSources.cmake")
file(READ "${modules}/toolchains/Toolchains.v2.lock.json" lock)

# No Windows record in either host or target position for the Linux / PS1 case.
string(JSON reference REMOVE "${lock}" packages windows-x86_64)
string(JSON reference REMOVE "${reference}" packages linux-x86_64 windows-x86_64)
alpha_project_source_plan(linux-x86_64 "linux-x86_64/linux-x86_64;linux-x86_64/tools")
if(NOT source_targets STREQUAL "linux-x86_64" OR NOT source_components STREQUAL "gcc;binutils"
   OR NOT gcc_version STREQUAL "16.2.0")
    message(FATAL_ERROR "Unexpected native plan: ${source_targets} / ${source_components}")
endif()
alpha_project_source_plan(linux-x86_64 "linux-x86_64/ps1-mipsel;sdk/ps1-mipsel")
if(NOT source_targets STREQUAL "linux-x86_64;ps1-mipsel" OR "mingw" IN_LIST source_components)
    message(FATAL_ERROR "Unexpected PS1 prerequisites")
endif()
set(reference "${lock}")
foreach(request IN ITEMS windows-x86_64/tools linux-x86_64/windows-x86_64 windows-x86_64/linux-x86_64)
    alpha_project_source_plan(linux-x86_64 "${request}")
    if(NOT source_targets STREQUAL "linux-x86_64;windows-x86_64" OR NOT "mingw" IN_LIST source_components
       OR NOT mingw_id OR NOT source_dir_mingw STREQUAL "mingw-w64")
        message(FATAL_ERROR "Missing compiler prerequisites for ${request}")
    endif()
endforeach()
alpha_project_source_plan(linux-x86_64 "windows-x86_64/ps1-mipsel")
if(NOT source_targets STREQUAL "linux-x86_64;windows-x86_64;ps1-mipsel")
    message(FATAL_ERROR "Invalid compiler build order: ${source_targets}")
endif()

# Inspect the Canadian cross arguments without compiling GCC in a unit test.
set(machine linux-x86_64)
alpha_target_get("${machine}" TRIPLE build_triple)
set(work "${CMAKE_CURRENT_BINARY_DIR}/plan")
set(native "${work}/native")
function(alpha_portable_host_deps)
endfunction()
function(run_recipe name script)
    if(NOT name STREQUAL "windows-x86_64-ps1-mipsel"
       OR NOT "-DALPHA_BUILD_TRIPLE=x86_64-pc-linux-gnu" IN_LIST ARGN
       OR NOT "-DALPHA_HOST_TRIPLE=x86_64-w64-mingw32" IN_LIST ARGN
       OR NOT "-DALPHA_TARGET_TRIPLE=mipsel-none-elf" IN_LIST ARGN
       OR NOT "-DALPHA_HOST_ROOT=${work}/linux-x86_64-windows-x86_64/install" IN_LIST ARGN)
        message(FATAL_ERROR "Invalid Canadian cross: ${name} ${ARGN}")
    endif()
    set_property(GLOBAL PROPERTY tested TRUE)
endfunction()
alpha_windows_build_compiler(windows-x86_64 ps1-mipsel "${work}/windows/install")
get_property(tested GLOBAL PROPERTY tested)
if(NOT tested)
    message(FATAL_ERROR "Recipe not invoked")
endif()
