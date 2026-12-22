include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Optimization.cmake")

option(ALPHA_LTO_DYNAMIC_MODULES
    "Enable LTO for dynamically loaded AlphaEngine modules" OFF)

function(alpha_desktop_apply_optimization target)

    if(NOT TARGET "${target}")
        return()
    endif()

    get_target_property(imported "${target}" IMPORTED)
    get_target_property(type "${target}" TYPE)

    if(imported)
        return()
    endif()

    if(type MATCHES "^(SHARED|MODULE)_LIBRARY$"
       AND NOT ALPHA_LTO_DYNAMIC_MODULES)

        set_property(TARGET "${target}"
            PROPERTY ALPHA_DISABLE_LTO TRUE)

    endif()


    if(MINGW AND type MATCHES "^(SHARED|MODULE)_LIBRARY$")

        get_target_property(explicit_exports
            "${target}" ALPHA_EXPLICIT_EXPORTS)

        if(NOT explicit_exports)

            set_property(TARGET "${target}"
                PROPERTY ALPHA_DISABLE_LTO TRUE)

            message(STATUS
                "Alpha LTO: ${target} disabled until explicit export migration")

        endif()

    endif()

    if(ALPHA_LUA_HINTS)

        set_property(TARGET "${target}"
            PROPERTY ALPHA_DISABLE_LTO TRUE)

    endif()

    alpha_apply_optimization("${target}")

endfunction()

function(alpha_desktop_optimize_systems)

    get_target_property(systems AlphaSDK ALPHA_SYSTEMS)

    foreach(target IN LISTS systems)

        if(NOT TARGET "${target}")
            continue()
        endif()

        get_target_property(real "${target}" ALIASED_TARGET)

        if(real)
            set(target "${real}")
        endif()

        alpha_desktop_apply_optimization("${target}")

    endforeach()

endfunction()
