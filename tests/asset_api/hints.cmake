cmake_minimum_required(VERSION 3.28...3.30)
file(READ "${HINTS}" engine)
foreach(fragment IN ITEMS
        "|Alpha.Assets.Palette|Alpha.Resource"
        [=[---@class Alpha.Assets.Palette : Alpha.Resource
---@field type "Palette"]=]
        "---@field name string" "---@field opacity number" "---@field edition integer"
        "---@field hdr boolean" "---@field rgb integer[]" "---@field names string[]"
        "---@overload fun(self: Alpha.Assets.Palette, key: string): integer"
        "---@param index integer\n---@return integer\nfunction object:channel(index)"
        "---@param suffix string\n---@return string\nfunction object:tag(suffix)"
        "---@return integer?\n---@return string?\nfunction object:checked(index)")
    string(FIND "${engine}" "${fragment}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "Missing reflected asset declaration: ${fragment}")
    endif()
endforeach()
if(engine MATCHES "---@field (secret|raw|samples) |object:(hidden|reset|channels)[(]|@ALPHA_")
    message(FATAL_ERROR "Unexpected declaration in resource hints")
endif()

find_program(LUAJIT luajit NO_CMAKE_FIND_ROOT_PATH)
if(LUAJIT)
    get_filename_component(directory "${HINTS}" DIRECTORY)
    execute_process(COMMAND "${LUAJIT}" -e "assert(loadfile('AlphaEngine.lua'))"
        WORKING_DIRECTORY "${directory}" COMMAND_ERROR_IS_FATAL ANY)
endif()

set(refresh "${CMAKE_CURRENT_BINARY_DIR}/hints/Refresh.lua")
execute_process(COMMAND "${GENERATOR}" hints "${TEMPLATE}" components - - "${refresh}"
    --asset-modules "${MODULE}" "${MODULE}" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${refresh}" updated)
string(REGEX MATCHALL "---@class Alpha[.]Assets[.]Palette " entries "${updated}")
list(LENGTH entries count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "Expected one Palette class, got ${count}")
endif()
execute_process(COMMAND "${GENERATOR}" hints "${TEMPLATE}" components - - "${refresh}"
    COMMAND_ERROR_IS_FATAL ANY)
file(READ "${refresh}" updated)
if(updated MATCHES "Palette")
    message(FATAL_ERROR "Stale asset declaration after module removal")
endif()
file(REMOVE "${refresh}")
