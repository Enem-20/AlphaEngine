option(ALPHA_BUILD_MEGADRIVE_GCC "Build missing Mega Drive GCC from the pinned sources" ON)
option(ALPHA_MEGADRIVE_REFLECTION "Use C++26 static reflection for cartridge code" ON)
if(NOT ALPHA_MEGADRIVE_GCC_ROOT AND DEFINED ENV{ALPHA_MEGADRIVE_GCC_ROOT})
    set(ALPHA_MEGADRIVE_GCC_ROOT "$ENV{ALPHA_MEGADRIVE_GCC_ROOT}")
endif()
# Also upgrade a cached build directory created before freestanding headers
# were installed. Never modify an unrelated toolchain selected by the caller.
if(NOT CMAKE_TOOLCHAIN_FILE OR CMAKE_TOOLCHAIN_FILE STREQUAL "${CMAKE_CURRENT_LIST_DIR}/Toolchain.cmake")
    set(default_install "${CMAKE_SOURCE_DIR}/build/tools/megadrive/gcc16/install")
    if(ALPHA_BUILD_MEGADRIVE_GCC AND (NOT ALPHA_MEGADRIVE_GCC_ROOT OR
            ALPHA_MEGADRIVE_GCC_ROOT STREQUAL default_install))
        set(ALPHA_MEGADRIVE_GCC_ROOT "${default_install}")
        set(headers "${default_install}/m68k-elf/include/c++/16.2.0")
        if(NOT EXISTS "${headers}/new" OR (ALPHA_MEGADRIVE_REFLECTION AND NOT EXISTS "${headers}/meta") OR
                (NOT EXISTS "${default_install}/bin/m68k-elf-g++" AND NOT EXISTS "${default_install}/bin/m68k-elf-g++.exe"))
            execute_process(COMMAND "${CMAKE_COMMAND}" "-DALPHA_MEGADRIVE_GCC_JOBS=${ALPHA_MEGADRIVE_GCC_JOBS}"
                -P "${CMAKE_CURRENT_LIST_DIR}/../../scripts/BuildMegaDriveGCC.cmake"
                COMMAND_ERROR_IS_FATAL ANY)
        endif()
    endif()
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/Toolchain.cmake" CACHE FILEPATH "Mega Drive toolchain")
endif()
project(AlphaEngine VERSION 0.42.0 LANGUAGES C CXX ASM)
if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "m68000" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "Use a fresh directory and the m68k-elf Toolchain.cmake for Mega Drive.")
endif()
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${PROJECT_BINARY_DIR}/install" CACHE PATH "SDK install directory" FORCE)
endif()
set(md "${CMAKE_CURRENT_LIST_DIR}")
set(backend src/engine/platform/megadrive)
include("${md}/Headers.cmake")
set(api "${PROJECT_BINARY_DIR}/sdk/include")
alpha_md_headers("${api}")
add_library(AlphaEngine STATIC ${backend}/MegaDrive.cpp src/engine/platform/freestanding/Memory.cpp
    ${backend}/Audio.cpp ${backend}/AudioHardware.cpp ${backend}/Device.cpp
    ${backend}/GameSlot.cpp src/engine/platform/ps1/Shared.cpp)
set_source_files_properties(src/engine/platform/freestanding/Memory.cpp PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")
add_library(Alpha::Engine ALIAS AlphaEngine)
set_target_properties(AlphaEngine PROPERTIES EXPORT_NAME Engine)
target_include_directories(AlphaEngine PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/${backend}/include>"
    "$<BUILD_INTERFACE:${api}>" "$<INSTALL_INTERFACE:include>")
if(ALPHA_MEGADRIVE_REFLECTION)
    target_compile_features(AlphaEngine PUBLIC cxx_std_26)
    target_compile_options(AlphaEngine PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:-freflection>")
    target_compile_definitions(AlphaEngine PUBLIC ALPHA_REQUIRE_STATIC_REFLECTION=1)
else()
    target_compile_features(AlphaEngine PUBLIC cxx_std_20)
endif()
target_compile_definitions(AlphaEngine PUBLIC ALPHA_MEGADRIVE=1 ALPHA_PACKED_GAME=1)
target_compile_options(AlphaEngine PUBLIC -m68000 -ffreestanding -fno-pic -ffunction-sections -fdata-sections
    "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-fno-threadsafe-statics;-fno-use-cxa-atexit>")
target_link_options(AlphaEngine INTERFACE -m68000)
include("${md}/Cartridge.cmake")
include(CMakePackageConfigHelpers)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
set(package lib/cmake/AlphaEngine)
set(scene_host "${PROJECT_BINARY_DIR}/scene-host")
configure_file(src/engine/authoring/NetworkTemplates.hpp
    "${scene_host}/Alpha/Engine/Authoring/NetworkTemplates.hpp" COPYONLY)
configure_file(src/engine/authoring/TileEdits.hpp
    "${scene_host}/Alpha/Engine/Authoring/TileEdits.hpp" COPYONLY)
foreach(file IN ITEMS Json.hpp Decimal.hpp Utf8.hpp Parser.cpp)
    configure_file("src/modules/json/${file}" "${scene_host}/Alpha/Json/${file}" COPYONLY)
endforeach()
configure_file(external/preloaded/includes/stb/stb_image.h "${scene_host}/stb_image.h" COPYONLY)
install(DIRECTORY "${md}/Scene2D" DESTINATION ${package})
install(DIRECTORY "${scene_host}/" DESTINATION ${package}/Scene2D/support)
install(FILES external/preloaded/includes/stb/LICENSE DESTINATION licenses RENAME stb.txt)
install(TARGETS AlphaEngine EXPORT AlphaEngineTargets ARCHIVE DESTINATION lib)
install(EXPORT AlphaEngineTargets NAMESPACE Alpha:: DESTINATION ${package})
install(FILES "${md}/AlphaEngineConfig.cmake" "${md}/Toolchain.cmake" "${md}/Cartridge.cmake"
    "${md}/Boot.S" "${md}/Cartridge.ld" "${md}/Cartridge.cpp" "${md}/Cartridge.hpp"
    "${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake" DESTINATION ${package})
install(DIRECTORY ${backend}/include/ "${api}/" DESTINATION include)
install(FILES LICENSE DESTINATION licenses RENAME AlphaEngine.txt)
install(DIRECTORY src/examples/Orbit DESTINATION examples)
install(DIRECTORY tests/benchmarks/megadrive-source-index DESTINATION benchmarks)
install(FILES cmake/toolchains/Toolchains.v2.lock.json DESTINATION toolchains)
option(ALPHA_MEGADRIVE_EXAMPLE "Build Orbit and check the cartridge image" ON)
if(ALPHA_MEGADRIVE_EXAMPLE)
    enable_testing()
    add_subdirectory(src/examples/Orbit)
    alpha_add_cartridge(AudioTest TITLE "ALPHA AUDIO TEST" SOURCES tests/megadrive_audio.cpp)
    find_program(ALPHA_QEMU_M68K qemu-m68k NO_CMAKE_FIND_ROOT_PATH)
    foreach(name IN ITEMS runtime physics)
        add_executable(md_${name} "tests/megadrive_${name}.cpp")
        target_link_libraries(md_${name} PRIVATE Alpha::Engine gcc)
        target_link_options(md_${name} PRIVATE -nostdlib -static -Wl,-e,_start,--gc-sections)
        if(ALPHA_QEMU_M68K)
            add_test(NAME megadrive_${name} COMMAND "${ALPHA_QEMU_M68K}" -cpu m68000 "$<TARGET_FILE:md_${name}>")
            set_tests_properties(megadrive_${name} PROPERTIES TIMEOUT 15)
        endif()
    endforeach()
    alpha_md_host_tool(AlphaCartridgeCheck "${PROJECT_SOURCE_DIR}/tests/megadrive_cartridge.cpp" "${md}/Cartridge.hpp")
    add_test(NAME cartridge_validation COMMAND "$<TARGET_FILE:AlphaCartridgeCheck>" "${PROJECT_BINARY_DIR}/bin/Orbit.bin")
    set(test_png "${PROJECT_SOURCE_DIR}/src/examples/AlphaDemo/assets/materials/crystal.png")
    alpha_md_host_tool(AlphaGraphicsCheck "${PROJECT_SOURCE_DIR}/tests/megadrive_graphics.cpp"
        "${md}/Scene2D/Graphics.hpp" "${scene_host}/stb_image.h" INCLUDES "${md}/Scene2D" "${scene_host}")
    add_test(NAME megadrive_graphics COMMAND "$<TARGET_FILE:AlphaGraphicsCheck>" "${test_png}")
    get_filename_component(bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(prefix "${bin}" DIRECTORY)
    add_test(NAME megadrive_consumer COMMAND "${CMAKE_COMMAND}"
        "-DBUILD=${PROJECT_BINARY_DIR}" "-DCONFIG=$<CONFIG>" "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DCOMPILER_ROOT=${prefix}" "-DQEMU=${ALPHA_QEMU_M68K}" -P "${PROJECT_SOURCE_DIR}/tests/megadrive_consumer.cmake")
    add_test(NAME megadrive_scene COMMAND "${CMAKE_COMMAND}"
        "-DBUILD=${PROJECT_BINARY_DIR}" "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DCOMPILER_ROOT=${prefix}" "-DPNG=${test_png}" -P "${PROJECT_SOURCE_DIR}/tests/megadrive_scene.cmake")
    add_test(NAME megadrive_project COMMAND "${CMAKE_COMMAND}"
        "-DBUILD=${PROJECT_BINARY_DIR}" "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DCOMPILER_ROOT=${prefix}" -P "${PROJECT_SOURCE_DIR}/tests/megadrive_project.cmake")
    set(ALPHA_BLASTEM_CORE "" CACHE FILEPATH "Optional local BlastEm libretro core for Orbit gameplay tests")
    if(ALPHA_BLASTEM_CORE)
        alpha_md_host_tool(AlphaMegaDriveEmulator "${PROJECT_SOURCE_DIR}/tests/megadrive_emulator.cpp")
        add_test(NAME Audio_emulator COMMAND "$<TARGET_FILE:AlphaMegaDriveEmulator>"
            "${PROJECT_BINARY_DIR}/bin/AudioTest.bin"
            --core "${ALPHA_BLASTEM_CORE}" --audio)
        add_test(NAME Orbit_emulator COMMAND "$<TARGET_FILE:AlphaMegaDriveEmulator>"
            "${PROJECT_BINARY_DIR}/bin/Orbit.bin"
            --core "${ALPHA_BLASTEM_CORE}" --output "${PROJECT_BINARY_DIR}/captures")
        set_tests_properties(Audio_emulator Orbit_emulator PROPERTIES TIMEOUT 90)
    endif()
endif()
