include_guard(GLOBAL)

function(alpha_configure_native_runtime)
    set(dirs "${CMAKE_BUILD_RPATH}")
    # SDK binaries built with managed GCC can require a newer libstdc++ ABI
    # than the host provides. Keep that runtime when replacing the build RPATH.
    set(bundle_gnu "${ALPHA_BUNDLE_RUNTIME}")
    if(ALPHA_USE_MANAGED_NATIVE_GCC AND ALPHA_GCC_INSTALL_DIR)
        set(bundle_gnu ON)
    endif()
    foreach(name IN ITEMS libstdc++.so.6 libgcc_s.so.1)
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" "-print-file-name=${name}"
            OUTPUT_VARIABLE path OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY)
        if(NOT IS_ABSOLUTE "${path}" OR NOT EXISTS "${path}")
            message(FATAL_ERROR "GNU runtime not found: ${name}: ${path}")
        endif()
        file(REAL_PATH "${path}" real)
        get_filename_component(dir "${real}" DIRECTORY)
        list(APPEND dirs "${dir}")
        if(bundle_gnu)
            install(FILES "${real}" DESTINATION bin RENAME "${name}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES dirs)
    set(CMAKE_BUILD_RPATH "${dirs}" PARENT_SCOPE)
    # Existing engine/module targets override this with $ORIGIN or $ORIGIN/..
    set(CMAKE_INSTALL_RPATH "$ORIGIN;$ORIGIN/.." PARENT_SCOPE)
    if(bundle_gnu AND EXISTS "${ALPHA_GCC_SOURCE_DIR}/COPYING.RUNTIME")
        install(FILES "${ALPHA_GCC_SOURCE_DIR}/COPYING.RUNTIME" DESTINATION licenses RENAME GCC-Runtime.txt)
        install(FILES "${ALPHA_GCC_SOURCE_DIR}/COPYING3" DESTINATION licenses RENAME GCC-GPL3.txt)
    endif()
endfunction()
