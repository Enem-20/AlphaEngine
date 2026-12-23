include_guard(GLOBAL)

option(ALPHA_BUNDLE_WINDOWS_RUNTIME
    "Bundle GNU runtime libraries for Windows targets" ON)

function(alpha_install_windows_runtime)
    if(NOT WIN32 OR NOT ALPHA_BUNDLE_WINDOWS_RUNTIME)
        return()
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        return()
    endif()

    set(required_libraries libstdc++-6.dll libgcc_s_seh-1.dll)
    set(optional_libraries libwinpthread-1.dll libatomic-1.dll)
    get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine
        OUTPUT_VARIABLE target_triple OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    set(runtime_dirs "${compiler_bin}")
    if(target_triple MATCHES "^[a-zA-Z0-9_]+(-[a-zA-Z0-9_]+)*-mingw32$")
        get_filename_component(prefix "${compiler_bin}" DIRECTORY)
        list(APPEND runtime_dirs "${prefix}/${target_triple}/bin")
    endif()

    foreach(library IN LISTS required_libraries optional_libraries)
        execute_process(
            COMMAND "${CMAKE_CXX_COMPILER}" "-print-file-name=${library}"
            RESULT_VARIABLE result
            OUTPUT_VARIABLE reported_path
            ERROR_VARIABLE diagnostic
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        file(TO_CMAKE_PATH "${reported_path}" path)
        if(NOT "${result}" STREQUAL "0" OR NOT IS_ABSOLUTE "${path}"
           OR NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
            set(path "")
            foreach(directory IN LISTS runtime_dirs)
                if(EXISTS "${directory}/${library}" AND NOT IS_DIRECTORY "${directory}/${library}")
                    set(path "${directory}/${library}")
                    break()
                endif()
            endforeach()
        endif()
        if(NOT path)
            if(library IN_LIST required_libraries)
                message(FATAL_ERROR
                    "Required Windows runtime not found: ${library}\n"
                    "Compiler: ${CMAKE_CXX_COMPILER}\n"
                    "GCC lookup (${result}): ${reported_path}\n"
                    "DLL directories checked: ${runtime_dirs}\n${diagnostic}")
            endif()
            message(STATUS "Optional Windows runtime unavailable: ${library}")
            continue()
        endif()
        message(STATUS "Bundling Windows runtime: ${path}")
        install(FILES "${path}" DESTINATION bin RENAME "${library}"
            COMPONENT Runtime)
    endforeach()
endfunction()
