cmake_minimum_required(VERSION 3.28)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(PixelRelayDOS LANGUAGES CXX)
    find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)
    enable_testing()
endif()
alpha_add_dos_game(PixelRelay OUTPUT RELAY main.cpp)
get_target_property(image PixelRelay ALPHA_DOS_IMAGE)
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
    set(installDependency BUILD_DEPENDS PixelRelay)
endif()
install(FILES "${image}" DESTINATION bin ${installDependency})

# Optional hardware test. The boot sector embeds the exact game image, with
# no dependency on an installed copy or distribution of DOS.
find_program(qemu qemu-system-i386 NO_CMAKE_FIND_ROOT_PATH)
if(qemu)
    add_library(DosBoot OBJECT Boot.cpp)
    target_link_libraries(DosBoot PRIVATE Alpha::Engine)
    set(script "${CMAKE_CURRENT_SOURCE_DIR}/Boot.ld")
    set(disk "${CMAKE_CURRENT_BINARY_DIR}/relay.img")
    add_custom_command(OUTPUT "${disk}"
        COMMAND "${CMAKE_LINKER}" -m elf_i386 -T "${script}" -o "${disk}" $<TARGET_OBJECTS:DosBoot> -b binary "${image}"
        DEPENDS "${script}" DosBoot $<TARGET_OBJECTS:DosBoot> PixelRelay "${image}" VERBATIM)
    add_custom_target(DosTestDisk ALL DEPENDS "${disk}")
    add_test(NAME dos_boot COMMAND "${CMAKE_COMMAND}" "-DQEMU=${qemu}" "-DDISK=${disk}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Run.cmake")
endif()
