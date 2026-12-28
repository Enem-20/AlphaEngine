function(alpha_play_reload target)
    if(DEFINED ALPHA_GAME_HOT_RELOAD AND NOT ALPHA_GAME_HOT_RELOAD)
        return()
    endif()
    set(inputs ${alpha_component_sources})
    foreach(root IN ITEMS src include cmake tools editor)
        file(GLOB_RECURSE files CONFIGURE_DEPENDS LIST_DIRECTORIES FALSE "${CMAKE_CURRENT_SOURCE_DIR}/${root}/*")
        list(FILTER files INCLUDE REGEX "[.](h|hh|hpp|hxx|ipp|inl|inc|tpp|cppm|cmake)$")
        list(APPEND inputs ${files})
    endforeach()
    file(GLOB_RECURSE sdk_files LIST_DIRECTORIES FALSE
        "${AlphaEngine_DIR}/../../../include/Alpha/Engine/*.hpp"
        "${AlphaEngine_DIR}/../../../include/Alpha/Contracts/*.hpp"
        "${AlphaEngine_DIR}/project/levels/cmake/*.hpp"
        "${CMAKE_CURRENT_BINARY_DIR}/scene-code/*.hpp")
    list(APPEND inputs ${sdk_files} "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/game.features.cmake")
    list(SORT inputs)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/alpha-game/${target}/$<CONFIG>/reload")
    set(options "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_CXX_FLAGS} $<CONFIG>")
    foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES CMAKE_BUILD_TYPE)
        string(TOUPPER "${config}" variant)
        string(APPEND options " $<$<CONFIG:${config}>:${CMAKE_CXX_FLAGS_${variant}}>")
    endforeach()
    foreach(prop IN ITEMS CXX_STANDARD CXX_EXTENSIONS COMPILE_OPTIONS COMPILE_DEFINITIONS INCLUDE_DIRECTORIES)
        string(APPEND options "\n${prop}=$<TARGET_PROPERTY:${target},${prop}>")
    endforeach()
    file(GENERATE OUTPUT "${directory}/options-$<COMPILE_LANGUAGE>" CONTENT "${options}" TARGET ${target})
    file(GENERATE OUTPUT "${directory}/headers" CONTENT "$<JOIN:${inputs},\n>\n")
    set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlayIdentity.cmake")
    add_custom_command(OUTPUT "${directory}/PlayIdentity.cpp"
        COMMAND "${CMAKE_COMMAND}" "-DROOT=${directory}" -P "${script}"
        DEPENDS "${directory}/options-CXX" "${directory}/headers" "${script}" ${inputs}
        VERBATIM)
    target_sources(${target} PRIVATE "${directory}/PlayIdentity.cpp")
    target_compile_definitions(${target} PRIVATE ALPHA_PLAY_RELOAD=1)
endfunction()
