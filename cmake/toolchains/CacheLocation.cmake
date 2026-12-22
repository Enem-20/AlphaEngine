include_guard(GLOBAL)

# A configured mirror may contain only some packages or an older release.
# Keep an existing file authoritative so a bad digest cannot be hidden by a fallback.
function(alpha_archive_path out directory cache filename)
    set(path "${directory}/${filename}")
    if(NOT EXISTS "${path}" AND cache AND EXISTS "${cache}/packages/${filename}")
        set(path "${cache}/packages/${filename}")
    endif()
    set(${out} "${path}" PARENT_SCOPE)
endfunction()

function(alpha_toolchain_default_cache out)
    if(DEFINED ENV{ALPHA_TOOLCHAIN_V2_CACHE}
       AND NOT "$ENV{ALPHA_TOOLCHAIN_V2_CACHE}" STREQUAL "")

        set(root "$ENV{ALPHA_TOOLCHAIN_V2_CACHE}")

    elseif(CMAKE_HOST_WIN32)

        if(NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
            set(root "$ENV{LOCALAPPDATA}/AlphaEngine/toolchains")
        elseif(NOT "$ENV{USERPROFILE}" STREQUAL "")
            set(root "$ENV{USERPROFILE}/AppData/Local/AlphaEngine/toolchains")
        else()
            message(FATAL_ERROR
                "Cannot determine Windows user cache directory")
        endif()

    elseif(CMAKE_HOST_UNIX)

        if(NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
            set(root "$ENV{XDG_CACHE_HOME}/alphaengine/toolchains")
        elseif(NOT "$ENV{HOME}" STREQUAL "")
            set(root "$ENV{HOME}/.cache/alphaengine/toolchains")
        else()
            message(FATAL_ERROR
                "Cannot determine Unix user cache directory")
        endif()

    else()
        message(FATAL_ERROR
            "Unsupported toolchain host: ${CMAKE_HOST_SYSTEM_NAME}")
    endif()

    file(TO_CMAKE_PATH "${root}" root)

    if(NOT IS_ABSOLUTE "${root}")
        message(FATAL_ERROR
            "Toolchain cache must be an absolute path: ${root}")
    endif()

    cmake_path(NORMAL_PATH root)

    set(${out} "${root}" PARENT_SCOPE)
endfunction()
