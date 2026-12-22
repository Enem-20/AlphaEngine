include_guard(GLOBAL)

# Use only the private prefix owned by this build. Starting a fresh Wine
# desktop for every driver, archiver and linker probe can exhaust timeouts.
function(alpha_prepare_wine prefix)
    if(NOT IS_ABSOLUTE "${prefix}" OR NOT CMAKE_HOST_LINUX)
        message(FATAL_ERROR "Expected a private Wine prefix on Linux")
    endif()
    find_program(server NAMES wineserver wineserver64 REQUIRED)
    find_program(launcher NAMES wine REQUIRED)
    file(MAKE_DIRECTORY "${prefix}")
    set(ENV{WINEPREFIX} "${prefix}")
    set(ENV{WINEDEBUG} -all)
    set(ENV{WINEDLLOVERRIDES} "mscoree,mshtml=")
    unset(ENV{DISPLAY})
    unset(ENV{WAYLAND_DISPLAY})
    # An already running server may reject a second start. In both cases
    # verify the actual client, without sharing pipes with compiler probes.
    execute_process(COMMAND "${server}" -p120
        INPUT_FILE /dev/null OUTPUT_FILE /dev/null ERROR_FILE /dev/null)
    # Wine starts its console helper lazily after the first client. Keep the
    # helper's inherited handles off the pipes that CMake uses for real probes.
    foreach(command IN ITEMS exit ver)
        execute_process(COMMAND "${launcher}" cmd /c "${command}" INPUT_FILE /dev/null
            OUTPUT_FILE "${prefix}/startup-${command}.log" ERROR_FILE "${prefix}/startup-${command}.log"
            TIMEOUT 120 COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
endfunction()
