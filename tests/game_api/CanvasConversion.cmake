cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/CompileCanvas.cmake")
file(MAKE_DIRECTORY "${dir}")
if(ALPHA_WIDGET_SCHEMA)
    cmake_path(GET ALPHA_WIDGET_SCHEMA PARENT_PATH tools)
    file(READ "${tools}/AlphaWidgets.lua" hints)
    file(READ "${tools}/alpha-ui.schema.json" schema)
    string(JSON child TYPE "${schema}" definitions child oneOf)
    if(NOT child STREQUAL "ARRAY" OR NOT schema MATCHES "readFrom" OR NOT hints MATCHES "function ui:attach"
       OR NOT hints MATCHES "kind:'Slider'" OR hints MATCHES "@ALPHA_")
        message(FATAL_ERROR "Incomplete widget completion metadata")
    endif()
endif()
file(WRITE "${dir}/style.lua" [=[ui:mount(Canvas{theme="Walnut",screen="hud",attachTo="frame#slot",
    Group{style="Pine", scope="Subtree",
        Group{style="Slate", scope="Children", Button{Label{text="Continue"}}},
        Group{style="Original", scope="Descendants", Label{style="Plum", scope="Self", text="Title"}}},
    Label{style="Original", text="Caption"}})]=])
alpha_convert_canvas("${dir}/style.lua" "${dir}/style.json" Styled)
alpha_convert_canvas("${dir}/style.json" "${dir}/style.hpp" Styled)
alpha_convert_canvas("${dir}/style.hpp" "${dir}/result.lua" Styled)
alpha_canvas_read("${dir}/style.lua" before)
alpha_canvas_read("${dir}/result.lua" after)
string(JSON same EQUAL "${before}" "${after}")
if(NOT same)
    message(FATAL_ERROR "Canvas styles changed during conversion")
endif()
set(source "${CMAKE_CURRENT_LIST_DIR}/column.lua")
alpha_convert_canvas("${source}" "${dir}/column.json" Test)
alpha_convert_canvas("${dir}/column.json" "${dir}/column.hpp" Test)
alpha_convert_canvas("${dir}/column.hpp" "${dir}/column.lua" Test)
alpha_canvas_read("${source}" original)
alpha_canvas_read("${dir}/column.lua" converted)
string(JSON same EQUAL "${original}" "${converted}")
if(NOT same)
    message(FATAL_ERROR "Canvas round trip changed the widget tree")
endif()

set(cli "${CMAKE_CURRENT_LIST_DIR}/../../cmake/ui.cmake")
if(ALPHA_CANVAS_TOOL)
    get_filename_component(tool_dir "${ALPHA_CANVAS_TOOL}" DIRECTORY)
    set(ENV{ALPHA_CANVAS_TOOLS} "${tool_dir}")
endif()
string(RANDOM LENGTH 10 run)
set(batch "${dir}/${run}")
file(MAKE_DIRECTORY "${batch}/nested folder")
file(COPY "${source}" DESTINATION "${batch}/nested folder")
file(COPY "${source}" DESTINATION "${batch}")
file(WRITE "${batch}/nested folder/other.lua" "error('not UI')")
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" cpp,json "${batch}" --match "^nested.*[.]lua$"
                COMMAND_ERROR_IS_FATAL ANY)
set(panel "${batch}/nested folder/column")
if(NOT EXISTS "${panel}.hpp" OR NOT EXISTS "${panel}.json" OR EXISTS "${batch}/column.hpp")
    message(FATAL_ERROR "Invalid batch conversion")
endif()
file(WRITE "${panel}.json" "keep")
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" json -- "${batch}/column.lua" "${panel}.lua"
                RESULT_VARIABLE conflict ERROR_QUIET)
file(READ "${panel}.json" existing)
if(NOT conflict OR NOT existing STREQUAL "keep" OR EXISTS "${batch}/column.json")
    message(FATAL_ERROR "Failed to protect existing output")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" json -- "${batch}/column.lua"
                COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${batch}/column.json")
    message(FATAL_ERROR "Missing editor conversion output")
endif()

set(editor "${CMAKE_CURRENT_LIST_DIR}/../../src/tools/editor/Default.lua")
file(COPY "${editor}" DESTINATION "${batch}")
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" cpp,json "${batch}/Default.lua"
                COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${batch}/Default.json" "${batch}/layout.json")
file(RENAME "${batch}/Default.hpp" "${batch}/compiled.hpp")
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" lua "${batch}/layout.json" "${batch}/compiled.hpp"
                COMMAND_ERROR_IS_FATAL ANY)
find_program(interpreter NAMES lua luajit REQUIRED)
execute_process(COMMAND "${interpreter}" "${CMAKE_CURRENT_LIST_DIR}/EditorCanvasChecks.lua"
                "${editor}" "${batch}/layout.lua" "${batch}/compiled.lua" COMMAND_ERROR_IS_FATAL ANY)

file(READ "${batch}/compiled.hpp" header)
string(REPLACE "AlphaEngine" "Updated title" header "${header}")
file(WRITE "${batch}/edited.hpp" "${header}")
alpha_convert_canvas("${batch}/edited.hpp" "${batch}/edited.json" Edited)
file(READ "${batch}/edited.json" updated)
if(NOT updated MATCHES "Updated title")
    message(FATAL_ERROR "Manual C++ layout changes were lost")
endif()

file(WRITE "${batch}/name.json" [=[{"type":"Canvas","children":[{"type":"Label","id":"status-line","text":"test","width":12}]}]=])
alpha_convert_canvas("${batch}/name.json" "${batch}/name.hpp" Screen)
file(READ "${batch}/name.hpp" header)
string(REPLACE [=["width", 12]=] [=["width", 32]=] header "${header}")
file(WRITE "${batch}/name.hpp" "${header}")
alpha_canvas_read("${batch}/name.hpp" updated)
string(JSON id GET "${updated}" children 0 id)
string(JSON width GET "${updated}" children 0 width)
if(NOT id STREQUAL "status-line" OR NOT width EQUAL 32)
    message(FATAL_ERROR "Manual widget changes or identifiers lost")
endif()

file(WRITE "${batch}/valid.lua" "ui:mount(Canvas{})")
file(WRITE "${batch}/invalid.lua" "ui:mount(Canvas{Label{text=function() return 'unsupported' end}})")
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" json "${batch}/valid.lua" "${batch}/invalid.lua"
                RESULT_VARIABLE rejected ERROR_QUIET)
file(GLOB leftovers "${batch}/valid*.json" "${batch}/invalid*.json")
if(NOT rejected OR leftovers)
    message(FATAL_ERROR "Failed conversion left partial output")
endif()

function(expect_rejected format input output)
    execute_process(COMMAND "${CMAKE_COMMAND}" -P "${cli}" "${format}" "${input}"
                    RESULT_VARIABLE rejected OUTPUT_QUIET ERROR_QUIET)
    if(NOT rejected OR EXISTS "${output}")
        message(FATAL_ERROR "Expected rejection of ${input} -> ${output}")
    endif()
endfunction()

string(REPLACE "if (mount() && layout.finish() && registerNames()) return true;"
    [=[if (mount() && layout.finish()) return tree.set(tree.at(1)->id(), "Label", "width", 55);]=] logic "${header}")
file(WRITE "${batch}/logic.hpp" "${logic}")
file(WRITE "${batch}/extra.hpp" "${header}\nvoid extra() {}\n")
expect_rejected(json "${batch}/logic.hpp" "${batch}/logic.json")
expect_rejected(lua "${batch}/extra.hpp" "${batch}/extra.lua")
file(WRITE "${batch}/duplicate.json" [=[{"type":"Canvas","children":[{"type":"Label","id":"a"},{"type":"Label","id":"a"}]}]=])
file(WRITE "${batch}/size.json" [=[{"type":"Canvas","children":[{"type":"Label","size":12,"fontSize":18}]}]=])
foreach(case IN ITEMS duplicate size)
    expect_rejected(lua "${batch}/${case}.json" "${batch}/${case}.lua")
    expect_rejected(cpp "${batch}/${case}.json" "${batch}/${case}.hpp")
endforeach()
file(WRITE "${batch}/bad.lua" "ui:mount(Canvas{Label{id='a'},Label{id='a'}})")
expect_rejected(json "${batch}/bad.lua" "${batch}/bad.json")

foreach(node IN ITEMS
    [=[{"type":"UnknownWidget"}]=]
    [=[{"type":"Label","scope":"Parent"}]=]
    [=[{"type":"Label","scope":true}]=]
    [=[{"type":"Label","typoWidth":12}]=]
    [=[{"type":"Label","text":"first\u0000second"}]=]
    [=[{"type":"Label","id":"ab\u0000cd"}]=]
    [=[{"type":"Label","width":false}]=]
    [=[{"type":"Button","normal":"#rrggbb"}]=]
    [=[{"type":"Label","align":"exceeds"}]=]
    [=[{"type":"Button","clicked":true}]=])
    file(WRITE "${batch}/wrong.json" "{\"type\":\"Canvas\",\"children\":[${node}]}")
    expect_rejected(cpp "${batch}/wrong.json" "${batch}/wrong.hpp")
    expect_rejected(lua "${batch}/wrong.json" "${batch}/wrong.lua")
endforeach()
file(WRITE "${batch}/literal.json" [=[{"type":"Canvas","children":[{"type":"Label","text":"first\\u0000second"}]}]=])
alpha_convert_canvas("${batch}/literal.json" "${batch}/literal.hpp" Literal)
alpha_canvas_read("${batch}/literal.hpp" preserved)
string(JSON text GET "${preserved}" children 0 text)
if(NOT text STREQUAL [=[first\u0000second]=])
    message(FATAL_ERROR "Literal escape was lost")
endif()
