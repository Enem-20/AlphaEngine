# Standalone COM games supply main(). Library consumers may use their own startup.
function(alpha_add_dos_game target)
    cmake_parse_arguments(PARSE_ARGV 1 game "" "OUTPUT" "")
    if(NOT DEFINED game_OUTPUT)
        set(game_OUTPUT "${target}")
    endif()
    string(LENGTH "${game_OUTPUT}" length)
    if(length GREATER 8 OR NOT game_OUTPUT MATCHES "^[A-Za-z0-9_-]+$")
        message(FATAL_ERROR "Use OUTPUT to select a DOS filename of 1 to 8 characters.")
    endif()
    set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/COM.ld")
    add_executable("${target}" ${game_UNPARSED_ARGUMENTS})
    target_link_libraries("${target}" PRIVATE Alpha::Engine)
    target_link_options("${target}" PRIVATE -nostdlib -static -no-pie
        "LINKER:-m,elf_i386,--build-id=none,--gc-sections,--undefined=alphaDosEntry,-T,${script}")
    set_target_properties("${target}" PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${script}")
    set(output "${PROJECT_BINARY_DIR}/bin/${game_OUTPUT}.COM")
    set_property(TARGET "${target}" PROPERTY ALPHA_DOS_IMAGE "${output}")
    add_custom_command(TARGET "${target}" POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/bin"
        COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${target}>" "${output}"
        BYPRODUCTS "${output}" VERBATIM)
endfunction()
