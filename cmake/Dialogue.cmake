include("${CMAKE_CURRENT_LIST_DIR}/StyleSheet.cmake")
function(alpha_dialogue_asset out relative)
    if(NOT relative MATCHES "^[a-zA-Z0-9_./ -]+$" OR relative MATCHES "[.][.]" OR IS_ABSOLUTE "${relative}")
        message(FATAL_ERROR "Invalid dialogue asset path: ${relative}")
    endif()
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/assets/${relative}")
    set(prefix "")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    if(out STREQUAL "ui")
        file(READ "${path}" layoutData)
        alpha_resolve_sheet(layoutData)
        if(ALPHA_EDITOR AND relative MATCHES "^ui/.*[.]ui[.]json$")
            string(REGEX REPLACE "^[ \r\n\t]*[{]" "" layoutData "${layoutData}")
            set(prefix "\n#if ALPHA_PLAY_MODULE\nR\"({\"$liveSource\":\"${relative}\",)\"\n#else\n\"{\"\n#endif\n")
        endif()
        string(HEX "${layoutData}" bytes)
    else()
        file(READ "${path}" bytes HEX)
    endif()
    string(REGEX REPLACE "(..)" "\\\\x\\1" escaped "${bytes}")
    set(${out} "${prefix}\"${escaped}\"" PARENT_SCOPE)
endfunction()

function(alpha_game_dialogue)
    file(GLOB manifest CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/dialogue.json")
    if(NOT manifest)
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
    file(READ "${manifest}" spec)
    foreach(field IN ITEMS entry layout font)
        string(JSON ${field} GET "${spec}" ${field})
    endforeach()
    string(HEX "${entry}" bytes)
    string(REGEX REPLACE "(..)" "\\\\x\\1" entry "${bytes}")
    alpha_dialogue_asset(ui "${layout}")
    alpha_dialogue_asset(metrics "${font}")
    string(JSON count LENGTH "${spec}" locales)
    if(count LESS 1)
        message(FATAL_ERROR "Expected a nonempty locales array in dialogue.json")
    endif()
    string(JSON preview ERROR_VARIABLE missing GET "${spec}" preview)
    if(missing OR NOT preview MATCHES "^[0-9]+$" OR preview GREATER 1024)
        set(preview 0)
    endif()
    math(EXPR last "${count}-1")
    set(locales "")
    foreach(i RANGE ${last})
        string(JSON name GET "${spec}" locales ${i} name)
        string(JSON path GET "${spec}" locales ${i} path)
        if(NOT name MATCHES "^[a-zA-Z0-9_-]+$")
            message(FATAL_ERROR "Invalid locale in dialogue.json")
        endif()
        alpha_dialogue_asset(book "${path}")
        string(APPEND locales "{\"${name}\",${book}},\n")
    endforeach()
    set(root "${CMAKE_CURRENT_BINARY_DIR}/dialogue")
    file(CONFIGURE OUTPUT "${root}/GameDialogue.hpp" CONTENT [=[
#pragma once
#include <Alpha/Engine/Dialogue.hpp>
#include <Alpha/Engine/BitmapFont.hpp>

namespace Gameplay::DialogueAssets {
inline constexpr char layoutPath[] = "@layout@";
inline constexpr char layout[] = @ui@;
inline constexpr unsigned preview = @preview@;
inline auto font() { return Alpha::Engine::UI::BitmapFont::parse("@font@", @metrics@); }
inline bool load(Alpha::Engine::Dialogue& story) {
    return story.prepare("@entry@", {@locales@});
}
}
]=] @ONLY)
    include_directories("${root}")
    add_compile_definitions(ALPHA_GAME_DIALOGUE=1)
endfunction()
