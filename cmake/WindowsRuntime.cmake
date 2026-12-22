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

    foreach(library IN LISTS required_libraries optional_libraries)
        execute_process(
            COMMAND "${CMAKE_CXX_COMPILER}" "-print-file-name=${library}"
            RESULT_VARIABLE result
            OUTPUT_VARIABLE path
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT "${result}" STREQUAL "0" OR NOT IS_ABSOLUTE "${path}"
           OR NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
            if(library IN_LIST required_libraries)
                message(FATAL_ERROR "Required Windows runtime not found: ${library}")
            endif()
            message(STATUS "Optional Windows runtime unavailable: ${library}")
            continue()
        endif()
        message(STATUS "Bundling Windows runtime: ${path}")
        install(FILES "${path}" DESTINATION bin RENAME "${library}"
            COMPONENT Runtime)
    endforeach()
endfunction()
