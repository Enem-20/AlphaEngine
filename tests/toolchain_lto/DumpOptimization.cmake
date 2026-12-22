include_guard(GLOBAL)

function(alpha_dump_target target)

    if(NOT TARGET "${target}")
        return()
    endif()

    message(STATUS "TARGET: ${target}")

    foreach(_property IN ITEMS
        TYPE
        IMPORTED
        SOURCE_DIR
        COMPILE_OPTIONS
        INTERFACE_COMPILE_OPTIONS
        LINK_OPTIONS
        INTERFACE_LINK_OPTIONS
        LINK_LIBRARIES
        INTERFACE_LINK_LIBRARIES
    )

        get_target_property(_value "${target}" "${_property}")

        if(_value)
            message(STATUS "  ${_property}: ${_value}")
        endif()

    endforeach()

endfunction()

function(alpha_dump_directory directory)

    get_property(_targets
        DIRECTORY "${directory}"
        PROPERTY BUILDSYSTEM_TARGETS)

    get_property(_imported
        DIRECTORY "${directory}"
        PROPERTY IMPORTED_TARGETS)

    foreach(_target IN LISTS _targets _imported)
        alpha_dump_target("${_target}")
    endforeach()

    get_property(_options
        DIRECTORY "${directory}"
        PROPERTY COMPILE_OPTIONS)

    message(STATUS "DIRECTORY: ${directory}")
    message(STATUS "  COMPILE_OPTIONS: ${_options}")

    get_property(_children
        DIRECTORY "${directory}"
        PROPERTY SUBDIRECTORIES)

    foreach(_child IN LISTS _children)
        alpha_dump_directory("${_child}")
    endforeach()

endfunction()

function(alpha_dump_finalize)
    alpha_dump_directory("${CMAKE_SOURCE_DIR}")
endfunction()

cmake_language(DEFER
    DIRECTORY "${CMAKE_SOURCE_DIR}"
    CALL alpha_dump_finalize)
