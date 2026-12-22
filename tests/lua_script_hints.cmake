cmake_minimum_required(VERSION 3.28...3.30)
string(RANDOM LENGTH 8 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/lua-script-hints-${suffix}")
set(lua "${root}/scripts/lua")
set(assets "${root}/assets")
file(WRITE "${lua}/Health.lua" [==[
local state = self.state
local function hidden() end
local privateLeft, privateRight = 1, 2
local note = [=[function quoted() end]=]
--[=[function commented() end]=]
display = "player"
active = true
function Awake() end
function Update(dt)
    function nested() end
end
---@param amount number
---@return number
function damage(amount)
    return amount
end
heal = function(value) end
function getHealth() return state.hp end
]==])
file(WRITE "${assets}/a/Enemy.lua" "function attack() end")
file(WRITE "${lua}/b/Enemy.lua" "function retreat() end")
file(WRITE "${lua}/Transform.lua" "function onTurn() end")
file(WRITE "${lua}/Score.lua" "function reset() end")
file(WRITE "${lua}/Controller.lua" "function jump() end")
file(WRITE "${root}/native.api" "AlphaAPI1:component\tScore\tPlayer.Score\nfield\tpoints\tinteger\nAlphaAPI1:asset\tGame.ScoreTable\nfield\tscores\tinteger[]\n")
file(WRITE "${root}/scripts.api" "AlphaAPI1:component\tController\nmethod\tmove\tvoid\tspeed:number\nAlphaAPI1:asset\tControls\nfield\tkeys\tstring[]\n")

function(generate)
    execute_process(COMMAND "${GENERATOR}" hints "${TEMPLATE}" components
        "${root}/native.api" "${root}/scripts.api" "${root}/AlphaEngine.lua" "${lua}" "${assets}" ${ARGN}
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${root}/AlphaEngine.lua" hints)
    set(hints "${hints}" PARENT_SCOPE)
endfunction()

function(expect)
    foreach(fragment IN LISTS ARGN)
        string(FIND "${hints}" "${fragment}" pos)
        if(pos EQUAL -1)
            message(FATAL_ERROR "Missing Lua component declaration: ${fragment}")
        endif()
    endforeach()
endfunction()

generate()
expect([=[---@alias Alpha.Scripts.Health.Key "Health"|"Health.lua"]=]
       "---@overload fun(name: Alpha.Scripts.Health.Key): Alpha.Scripts.Health?"
       "---@overload fun(self: Alpha.Self, name: Alpha.Scripts.Health.Key): Alpha.Scripts.Health?"
       "---@field display string" "---@field active boolean" "---@field damage fun(amount: number): number"
       "---@field heal fun(value: any)" "---@field getHealth fun()"
       [=[---@alias Alpha.Components.Score.Key "Score"|"Player.Score"]=]
       [=[---@alias Alpha.Scripts.Score.Key "Score.lua"]=]
       [=[---@alias Alpha.Components.Controller.Key "Controller"]=] "function object.move(speed)"
       "|Alpha.Assets.Controls|Alpha.Assets.Game.ScoreTable|Alpha.Resource"
       "---@field keys string[]" "---@field scores integer[]"
       [=[---@alias Alpha.Scripts.Controller.Key "Controller.lua"]=]
       [=[---@alias Alpha.Scripts.Transform.Key "Transform.lua"]=]
       [=["a/Enemy.lua"]=] [=["b/Enemy.lua"]=])
string(FIND "${hints}" "function ctx.resources()" start)
string(FIND "${hints}" "function ctx.getComponent(name)" finish)
if(start LESS 0 OR finish LESS start)
    message(FATAL_ERROR "Missing script context declarations")
endif()
math(EXPR length "${finish} - ${start}")
string(SUBSTRING "${hints}" ${start} ${length} context)
foreach(type IN ITEMS Scripts.Health Components.Score Components.Controller Transform)
    string(FIND "${context}" "---@overload fun(name: Alpha.${type}.Key): Alpha.${type}" pos)
    if(pos EQUAL -1 OR context MATCHES "self: Alpha.Self")
        message(FATAL_ERROR "Wrong context overload for ${type}")
    endif()
endforeach()
if(hints MATCHES [=["Enemy"|hidden|nested|quoted|commented|Alpha[.]Components[.]Controls|---@field (Awake|Update|privateLeft |privateRight )]=])
    message(FATAL_ERROR "Private, ambiguous or lifecycle declarations leaked into hints")
endif()

file(REMOVE "${assets}/a/Enemy.lua")
file(WRITE "${lua}/Health.lua" "function regenerate() end")
generate()
expect([=[---@alias Alpha.Scripts.Enemy.Key "Enemy"|"b/Enemy.lua"]=] "---@field regenerate fun()")
if(hints MATCHES "field damage |a/Enemy.lua")
    message(FATAL_ERROR "Stale Lua declarations after script edit")
endif()

file(WRITE "${root}/module" "AlphaAPI1:transform\tTransform\naxis\tx\naxis\ty\naxis\tz\nvector\tpivot\tsetPivot\n")
generate(--asset-modules "${root}/module")
expect("---@field pivot Alpha.Vec3" "---@field setPivot fun(x: number, y: number, z: number)"
       "function self.pivot() end" "function self.setPivot(x, y, z) end")
if(hints MATCHES "self[.]position[(]|field position Alpha[.]Vec3|self[.]setPosition[(]")
    message(FATAL_ERROR "Stale transform fields after changing the Lua module")
endif()
file(REMOVE_RECURSE "${root}")
