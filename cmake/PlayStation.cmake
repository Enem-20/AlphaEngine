# Standalone SDK consumers load this file before project(), without Bootstrap.cmake.
if(CMAKE_VERSION VERSION_LESS 3.30 AND NOT CMAKE_USER_MAKE_RULES_OVERRIDE_CXX)
    set(CMAKE_USER_MAKE_RULES_OVERRIDE_CXX "${CMAKE_CURRENT_LIST_DIR}/GNUStandard.cmake")
endif()

option(ALPHA_PS1_CXX26
    "Compile C++ for PlayStation in C++26 mode" ON)

foreach(key IN ITEMS
    ALPHA_PS1_SDK
    ALPHA_PS1_GXX
    ALPHA_PS1_STDLIB
)
    if(NOT ${key} AND DEFINED ENV{${key}})
        set(${key} "$ENV{${key}}")
    endif()
endforeach()

if(ALPHA_PS1_CXX26 AND NOT ALPHA_PS1_GXX)
    include("${CMAKE_CURRENT_LIST_DIR}/toolchains/Acquire.cmake")

    alpha_acquire_prebuilt_toolchain(
        alpha_ps1_prebuilt_root
        ps1-mipsel
    )

    if(alpha_ps1_prebuilt_root)
        alpha_get_prebuilt_drivers(
            "${alpha_ps1_prebuilt_root}"
            alpha_ps1_prebuilt_gcc
            alpha_ps1_prebuilt_gxx
        )

        set(alpha_ps1_prebuilt_stdlib
            "${alpha_ps1_prebuilt_root}/runtime")

        alpha_manifest_get(
            alpha_ps1_prebuilt_version
            "${alpha_ps1_prebuilt_root}/manifest.json"
            version
        )

        foreach(component IN ITEMS
            lib/libstdc++.a
            lib/libsupc++.a
            "include/c++/${alpha_ps1_prebuilt_version}/meta"
            "include/c++/${alpha_ps1_prebuilt_version}/format"
            "include/c++/${alpha_ps1_prebuilt_version}/mipsel-none-elf/bits/c++config.h"
        )
            if(NOT EXISTS "${alpha_ps1_prebuilt_stdlib}/${component}")
                message(FATAL_ERROR
                    "Incomplete PS1 prebuilt runtime: ${component}")
            endif()
        endforeach()

        set(ALPHA_PS1_GXX
            "${alpha_ps1_prebuilt_gxx}"
            CACHE FILEPATH "MIPS GCC C++ compiler" FORCE)

        # GCC and its patched freestanding STL form one package.
        # Never combine a V2 compiler with a legacy cached STL.
        set(ALPHA_PS1_STDLIB
            "${alpha_ps1_prebuilt_stdlib}"
            CACHE PATH "Freestanding PS1 libstdc++" FORCE)

        set(ALPHA_PS1_STDLIB
            "${alpha_ps1_prebuilt_stdlib}")

        set(ALPHA_PS1_PREBUILT_ROOT
            "${alpha_ps1_prebuilt_root}"
            CACHE INTERNAL "Selected PS1 toolchain package" FORCE)

        message(STATUS "PS1 prebuilt toolchain acquired")
        message(STATUS "  GCC: ${ALPHA_PS1_GXX}")
        message(STATUS "  STL: ${ALPHA_PS1_STDLIB}")
    endif()
endif()

set(local_tools "${CMAKE_SOURCE_DIR}/build/ps1-tools.txt")
if(EXISTS "${local_tools}")
    file(STRINGS "${local_tools}" paths)
    foreach(key IN ITEMS ALPHA_PS1_SDK ALPHA_PS1_GXX ALPHA_PS1_STDLIB)
        if(NOT paths)
            break()
        endif()
        list(POP_FRONT paths path)
        if(NOT ${key} AND EXISTS "${path}" AND NOT DEFINED ENV{${key}})
            set(${key} "${path}" CACHE STRING "Local PlayStation toolchain")
        endif()
    endforeach()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/PlayStationSDK.cmake")
set(ALPHA_PS1_ROOT "${ps1_root}")
set(CMAKE_TOOLCHAIN_FILE "${ps1_root}/lib/libpsn00b/cmake/sdk.cmake")
if(NOT EXISTS "${CMAKE_TOOLCHAIN_FILE}")
    message(FATAL_ERROR "PSn00bSDK not found at ${ps1_root}")
endif()
set(PSN00BSDK_TC "${ps1_root}" CACHE PATH "MIPS compiler prefix")

option(ALPHA_PS1_COMPACT "Optimize PS1 code size and preconvert textures to PS1 color precision" OFF)
option(ALPHA_PS1_OMIT_SOURCES "Omit raw PNG and OBJ files from GAME.PAK after compiling them" OFF)
set(ALPHA_PS1_GXX "$ENV{ALPHA_PS1_GXX}" CACHE FILEPATH "Optional MIPS GCC 16 C++ cross compiler")
option(ALPHA_BUILD_PS1_GCC "Bootstrap a local MIPS GCC 16 compiler" ON)
if(ALPHA_PS1_CXX26)
    if(ALPHA_BUILD_PS1_GCC AND NOT ALPHA_PS1_GXX)
        include("${CMAKE_CURRENT_LIST_DIR}/toolchains/Existing.cmake")
        include("${CMAKE_CURRENT_LIST_DIR}/toolchains/GCC/Recipes/PlayStation.cmake")
        alpha_ps1_source_config(gcc_root)
        if(CMAKE_HOST_WIN32)
            set(gcc_suffix ".exe")
        else()
            set(gcc_suffix "")
        endif()
        alpha_acquire_existing_toolchain(gcc_root ROOT "${gcc_root}"
            PREPARE alpha_prepare_ps1_gcc VALIDATE alpha_validate_ps1_gcc)
        set(ALPHA_PS1_GXX "${gcc_root}/install/bin/mipsel-none-elf-g++${gcc_suffix}")
        set(ALPHA_PS1_STDLIB "${gcc_root}/install/runtime"
            CACHE PATH "Freestanding PS1 libstdc++" FORCE)
    endif()
    if(ALPHA_PS1_GXX)
        set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/PlayStationGCC.cmake")
    else()
        set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/PlayStationClang.cmake")
    endif()
endif()

function(alpha_add_game target)
    cmake_parse_arguments(PARSE_ARGV 1 game "PORTABLE;CUSTOM_ENTRY;DEVICE_ENTRY;OWN_MAIN" "MAIN;SCRIPTS;LUA;ASSETS;DESKTOP_ASSETS;PS1_ASSETS;LIMITS" "")
    if(game_UNPARSED_ARGUMENTS OR game_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Unsupported PlayStation game options: ${game_UNPARSED_ARGUMENTS} ${game_KEYWORDS_MISSING_VALUES}")
    endif()
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlatformAssets.cmake")
    alpha_platform_assets("${target}" PS1)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/WorldPreflight.cmake")
    alpha_world_preflight("${game_ASSETS}" ps1 "${game_LIMITS}")
    if(NOT game_MAIN)
        set(game_MAIN main.cpp)
    endif()
    set(PSN00BSDK_EXECUTABLE_LINK_LIBRARIES Alpha::Engine)
    if(TARGET Alpha::PortableLua AND (NOT DEFINED ALPHA_GAME_LUA OR ALPHA_GAME_LUA))
        list(APPEND PSN00BSDK_EXECUTABLE_LINK_LIBRARIES Alpha::PortableLua)
    endif()
    psn00bsdk_add_executable(${target} GPREL "${game_MAIN}")
    set(capabilities "")
    list(APPEND capabilities
        "Dynamic libraries | unavailable, systems are linked statically"
        "Hot reload | unavailable"
        "Worker threads | unavailable, execution is single-threaded"
        "Windows | one fullscreen display, 320x240 in this implementation"
        "VSync | enabled for nonzero FPS limits"
        "MSAA | unavailable"
        "Programmable shaders and FXAA | unavailable"
        "LuaJIT | unavailable, optional portable Lua has separate limits"
        "Resources | packed assets with configured memory and object limits"
        "Files and saves | CD and memory card implementations")
    alpha_platform_capabilities(${target} PS1 ${capabilities})
    alpha_deploy_licenses(${target})
    if(ALPHA_PS1_COMPACT AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_link_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:--param=lto-partitions=4>")
        set_property(SOURCE "${game_MAIN}" APPEND PROPERTY COMPILE_OPTIONS
            "$<$<NOT:$<CONFIG:Debug>>:-fno-inline-functions;-finline-limit=50>")
    endif()
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/FixedGame.cmake")
    if(game_CUSTOM_ENTRY AND (game_PORTABLE OR game_LIMITS OR game_OWN_MAIN OR game_DEVICE_ENTRY))
        message(FATAL_ERROR "CUSTOM_ENTRY cannot be combined with PORTABLE, LIMITS, OWN_MAIN or DEVICE_ENTRY")
    endif()
    if(game_CUSTOM_ENTRY)
        set(game_OWN_MAIN ON)
        target_compile_definitions(${target} PRIVATE ALPHA_CONSOLE_ENTRY=1 ALPHA_GAME_TITLE="${target}")
        target_link_options(${target} PRIVATE LINKER:--wrap=main)
    endif()
    alpha_portable_game(${target})

    if(COMMAND alpha_apply_optimization)
        alpha_apply_optimization("${target}")
    endif()

    set(boot "${CMAKE_CURRENT_BINARY_DIR}/system.cnf")
    if(NOT DEFINED ALPHA_PS1_RAM_RESERVE)
        set(ALPHA_PS1_RAM_RESERVE 0)
    endif()
    set(check_ram "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/PlayStationMemory.cmake")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${check_ram}")
    set(ram_report "${CMAKE_CURRENT_BINARY_DIR}/${target}.memory")
    add_custom_command(TARGET ${target} POST_BUILD BYPRODUCTS "${ram_report}"
        COMMAND "${CMAKE_COMMAND}" "-DMAP=${CMAKE_CURRENT_BINARY_DIR}/${target}.map"
            "-DREPORT=${ram_report}" "-DRESERVE=${ALPHA_PS1_RAM_RESERVE}" -P "${check_ram}" VERBATIM)
    file(CONFIGURE OUTPUT "${boot}" CONTENT "BOOT=cdrom:\\PSX.EXE;1\nTCB=4\nEVENT=10\nSTACK=801FFFF0\n" NEWLINE_STYLE CRLF)
    set(layout "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlayStation.xml")
    set(plan "${CMAKE_CURRENT_BINARY_DIR}/${target}-plan.xml")
    set(disc_executable "${target}.exe")
    configure_file("${layout}" "${plan}")
    set(disc_executable "disc/${target}.exe")
    set(location_option --ps1-location)
    if(ALPHA_GAME_SCENES)
        set(location_option --require-ps1-location)
        target_link_options(${target} PRIVATE LINKER:--undefined=alpha_ps1_archive)
    endif()
    set(staged "${CMAKE_CURRENT_BINARY_DIR}/${disc_executable}")
    add_custom_command(OUTPUT "${staged}"
        BYPRODUCTS "${target}-sectors.h"
        COMMAND "${MKPSXISO}" -y -noisogen -lbahead "${target}-sectors.h" "${plan}"
        COMMAND "$<TARGET_FILE:Alpha::Pack>" "${location_option}" "${target}.exe" "${target}.map"
            "${alpha_game_archive}" "${target}-sectors.h" "${staged}"
        DEPENDS ${target} "${CMAKE_CURRENT_BINARY_DIR}/${target}.exe" "${CMAKE_CURRENT_BINARY_DIR}/${target}.map"
            "${boot}" "${alpha_game_archive}" "${plan}" AlphaPackBuild "$<TARGET_FILE:Alpha::Pack>"
        VERBATIM)
    psn00bsdk_add_cd_image(${target}Disc ${target} "${layout}"
        DEPENDS "${staged}" "${boot}" "${alpha_game_archive}" "${layout}")
    install(FILES "${staged}"
        "${CMAKE_CURRENT_BINARY_DIR}/${target}.bin" "${CMAKE_CURRENT_BINARY_DIR}/${target}.cue" DESTINATION bin)
    if(BUILD_TESTING)
        set(check "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/ps1_image.cmake")
        if(NOT EXISTS "${check}")
            set(check "${PROJECT_SOURCE_DIR}/tests/ps1_image.cmake")
        endif()
        add_test(NAME ${target}_image COMMAND "${CMAKE_COMMAND}" "-DGAME=${target}" "-DREQUIRE_LOCATION=${ALPHA_GAME_SCENES}"
            -P "${check}")
    endif()
endfunction()
