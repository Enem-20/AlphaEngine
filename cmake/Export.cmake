include_guard(GLOBAL)

include(GenerateExportHeader)

function(alpha_generate_export_header target component)

    if(NOT TARGET "${target}")
        message(FATAL_ERROR "Unknown export target: ${target}")
    endif()

    get_target_property(type "${target}" TYPE)
    get_target_property(imported "${target}" IMPORTED)

    if(imported)
        message(FATAL_ERROR
            "Cannot generate export header for imported target: ${target}")
    endif()

    if(NOT type MATCHES "^(STATIC|SHARED|MODULE)_LIBRARY$")
        message(FATAL_ERROR
            "Unsupported export target type: ${target}: ${type}")
    endif()

    string(MAKE_C_IDENTIFIER "${component}" identifier)
    string(TOUPPER "${identifier}" upper)

    set(base "ALPHA_${upper}")
    set(header "${component}Export.hpp")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/${header}")

    generate_export_header("${target}"
        BASE_NAME "${base}"
        EXPORT_MACRO_NAME "${base}_API"
        EXPORT_FILE_NAME "${output}"
        STATIC_DEFINE "${base}_STATIC"
    )

    target_include_directories("${target}" PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>"
        "$<INSTALL_INTERFACE:include/Alpha/${component}>"
    )

    if(type STREQUAL "STATIC_LIBRARY")

        target_compile_definitions("${target}" PUBLIC
            "${base}_STATIC"
        )

    else()

        set_target_properties("${target}" PROPERTIES
            WINDOWS_EXPORT_ALL_SYMBOLS OFF
        )

        if(MINGW)
            target_link_options("${target}" PRIVATE
                "LINKER:--exclude-all-symbols"
            )
        endif()

    endif()

    install(FILES "${output}"
        DESTINATION "include/Alpha/${component}"
    )

    set_property(TARGET "${target}"
        PROPERTY ALPHA_EXPLICIT_EXPORTS TRUE)

    message(STATUS
        "Alpha exports: ${target}, macro=${base}_API, type=${type}")

endfunction()
