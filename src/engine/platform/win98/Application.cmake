# Plain library consumers keep their own entry point. Standalone games opt into
# the CRT-free entry below and provide Win98::application(Mode).
function(alpha_add_win98_game target)
    add_executable("${target}" WIN32 ${ARGN})
    target_compile_options("${target}" PRIVATE -ffreestanding)
    target_link_libraries("${target}" PRIVATE Alpha::Engine gcc)
    target_link_options("${target}" PRIVATE -nostdlib -static "$<$<CONFIG:Release,MinSizeRel>:-s>"
        "LINKER:--entry,_alphaWin98Entry,--undefined,_alphaWin98Entry,--gc-sections"
        "LINKER:--subsystem,windows:4.0,--major-os-version,4,--minor-os-version,0"
        "LINKER:--disable-dynamicbase,--disable-nxcompat,--disable-large-address-aware,--no-insert-timestamp")
    set_target_properties("${target}" PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
    add_test(NAME "${target}_image" COMMAND "${CMAKE_COMMAND}"
        "-DIMAGE=$<TARGET_FILE:${target}>" "-DOBJDUMP=${CMAKE_OBJDUMP}"
        -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Validate.cmake")
endfunction()
