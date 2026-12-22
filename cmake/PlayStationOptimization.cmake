include_guard(GLOBAL)

function(alpha_ps1_release_sdk_optimization)

    if(NOT TARGET psn00bsdk)
        message(FATAL_ERROR
            "PSn00bSDK target is not initialized")
    endif()

    get_target_property(
        _options
        psn00bsdk
        INTERFACE_COMPILE_OPTIONS
    )

    if(NOT _options)
        message(FATAL_ERROR
            "PSn00bSDK compile options are missing")
    endif()

    set(_original
        "$<IF:$<CONFIG:Debug>,;-Og;-mdivide-breaks;,;-O2;>"
    )

    set(_replacement
        "$<$<CONFIG:Debug>:-mdivide-breaks>"
    )

    string(FIND "${_options}" "${_original}" _position)

    if(_position EQUAL -1)

        string(FIND
            "${_options}"
            "${_replacement}"
            _already_patched
        )

        if(NOT _already_patched EQUAL -1)
            return()
        endif()

        message(FATAL_ERROR
            "Unsupported PSn00bSDK optimization expression: ${_options}")
    endif()

    string(REPLACE
        "${_original}"
        "${_replacement}"
        _updated
        "${_options}"
    )

    set_property(
        TARGET psn00bsdk
        PROPERTY INTERFACE_COMPILE_OPTIONS
        "${_updated}"
    )

    message(STATUS
        "Alpha PS1: SDK optimization policy released")

endfunction()
