# The host compiler runs before system discovery because skeletons determine the registry.
function(alpha_import_assets project output)
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS
        "${project}/assets/animations/*" "${project}/assets/models/*"
        "${project}/imports/*" "${project}/animation-sources/*")
    file(GLOB settings CONFIGURE_DEPENDS "${project}/import.settings.json")
    if(NOT inputs AND NOT settings AND NOT EXISTS "${output}/index.json")
        return()
    endif()
    if(TARGET Alpha::Tool)
        get_target_property(tool Alpha::Tool IMPORTED_LOCATION)
    else()
        # FixedGame.cmake can be included later, when alpha_add_game creates the target.
        include("${AlphaEngine_DIR}/PackTool.cmake")
        alpha_prepare_importer(tool)
    endif()
    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR "Asset import requires an installed AlphaTool host executable")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tool}" ${inputs} ${settings})
    string(TOLOWER "${CMAKE_SYSTEM_NAME}" target)
    if(COMMAND psn00bsdk_add_cd_image)
        set(target ps1)
    endif()
    execute_process(COMMAND "${tool}" import "${project}" "${output}" "${target}"
                    COMMAND_ERROR_IS_FATAL ANY)
    # This includes external buffers/textures under assets but outside assets/models.
    file(STRINGS "${output}/dependencies.txt" dependencies ENCODING UTF-8)
    list(TRANSFORM dependencies PREPEND "${project}/")
    file(GLOB_RECURSE generated CONFIGURE_DEPENDS "${output}/assets/*" "${output}/animations/*")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${output}/index.json" "${output}/dependencies.txt" ${dependencies} ${generated})
    if(IS_DIRECTORY "${output}/assets")
        set(ALPHA_IMPORTED_ASSETS "${output}/assets" PARENT_SCOPE)
    endif()
endfunction()
