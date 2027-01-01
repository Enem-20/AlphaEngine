cmake_minimum_required(VERSION 3.28...3.30)

file(READ "${HINTS}/AlphaEngine.lua" engine)
file(READ "${HINTS}/GameScripts.lua" scripts)

function(expect source)
    foreach(fragment IN LISTS ARGN)
        string(FIND "${${source}}" "${fragment}" position)
        if(position EQUAL -1)
            message(FATAL_ERROR "Missing LuaLS declaration in ${source}: ${fragment}")
        endif()
    endforeach()
endfunction()

expect(engine "---@meta" "function self.setScale(x, y, z)" "function self:getComponent(name)"
       "---@class Alpha.ScriptContext\nctx = {}" "---@return Alpha.Resources\nfunction ctx.resources()"
       "function ctx.getComponent(name)" "function Resources.load(path)"
       [=[---@alias Alpha.Transform.Key "Transform"]=]
       "---@alias Alpha.ComponentName string|Alpha.Transform.Key"
       "---@overload fun(name: Alpha.Transform.Key): Alpha.Transform\n---@overload fun(name: Alpha.ComponentName)"
       "---@overload fun(self: Alpha.Self, name: Alpha.Transform.Key): Alpha.Transform"
       "---@field position Alpha.Vec3" "---@field rotation Alpha.Vec3" "---@field scale Alpha.Vec3"
       "---@field x number" "---@field y number" "---@field z number"
       "---@param name Alpha.ComponentName" "---@overload fun(name: Alpha.ComponentName): any"
       "function Resources.watch(path)" "function Texture:pixel(x, y)" "fun(dt: number)"
       "---@field width integer" "---@field height integer" "---@field frames integer"
       "---@class Alpha.MaterialAsset : Alpha.Resource" "---@field source string" "---@field filter 'nearest'|'linear'")
expect(scripts "---@meta" "cpp = {}")
if(engine MATCHES "GetComponent|@ALPHA_|AudioClip:frames|Alpha.Assets.(Texture|Model|AudioClip|Material)")
    message(FATAL_ERROR "Unexpected component alias or unexpanded annotation")
endif()
if(DEFINED BIN)
    if(EXISTS "${BIN}/assets/AlphaEngine.lua" OR EXISTS "${BIN}/assets/GameScripts.lua")
        message(FATAL_ERROR "LuaLS files must stay out of game assets")
    endif()
    if(NATIVE OR COMPAT)
        expect(engine [=[---@alias Alpha.Scripts.move.Key "move"|"move.lua"]=]
               "---@overload fun(name: Alpha.Scripts.move.Key): Alpha.Scripts.move?")
        file(READ "${HINTS}/Engine.lua" services)
        expect(services "Engine = {}" "engine = Engine"
               "---@return Alpha.Engine.Shared\nfunction Engine.shared()"
               "---@class Alpha.Engine.Shared" "function object.add(key, delta)"
               "function object.push(key, value)" "function object.take(key)"
               "---@return Alpha.Engine.Settings\nfunction Engine.settings()"
               "function object.maxFps()" "function object.setMaxFps(fps)"
               "function object.save()" "function object.reload()" "function object.restartRequired()"
               "function object.setVsync(enabled)" "function object.activePresentMode()"
               "function object.setFullscreen(enabled)"
               "---@return Alpha.Engine.Windows\nfunction Engine.windows()"
               "---@class Alpha.Engine.Windows" "function object.main()" "function object.focused()"
               "function object.get(id)" "function object.count()"
               "---@return Alpha.Engine.Window?\n---@return string?\nfunction object.create(title, width, height)"
               "---@class Alpha.Engine.Window" "function object.id()" "function object.isKeyPressed(key)"
               "---@return boolean?\n---@return string?\nfunction object.close()"
               "---@return Alpha.Engine.Camera2D?\n---@return string?\nfunction object.camera()"
               "---@class Alpha.Engine.Camera2D" "---@field zoom number" "function object.setCamera("
        )
        if(DOCUMENTS)
            expect(services "---@class Alpha.Engine.Settings\n---@field graphics { backend: string, vsync: boolean"
                   "maxFps: integer" "msaaSamples: integer" "---@field performance { workers: integer, adaptive: boolean }"
                   "---@field controls { sensitivity: number }"
                   "---@field game table<string, any>" "---@field apply fun(): boolean?, string?")
            if(PLAYBACK)
                expect(services "---@field audio { volume: number }")
            endif()
        elseif(services MATCHES "---@field (graphics|performance|apply|audio) ")
            message(FATAL_ERROR "Settings fields require document support")
        endif()
    endif()
    if(NATIVE)
        expect(services "function Engine.Log.info(message)" "function Engine.Scene.load(path)" "function Engine.Jobs.workerCount()" "function Engine.Jobs.workerIndex()")
        if(RENDERER)
            expect(services "Key = Engine.Key" "Space = 44" "function Engine.Input.isKeyPressed(key)"
                   "Engine.CullMode" "Engine.StencilOp" "Engine.Compare" "LessEqual = 4"
                   "function Engine.Renderer.backend()" "function Engine.Renderer.maxMaterialBytes()"
                   "function Engine.Renderer.maxMaterialTextures()" "function Engine.Renderer.activeMsaaSamples()"
                   "function Engine.Renderer.maxIndexedTextures()")
        endif()
        if(PLAYBACK)
            expect(services "function Engine.Audio.play(path)")
        endif()
        if(services MATCHES "context|NativeContext")
            message(FATAL_ERROR "Internal module context leaked into LuaLS")
        endif()
        expect(engine [=[---@alias Alpha.Components.Orbit.Key "Orbit"|"Demo.Orbit.v1"]=]
               [=[---@alias Alpha.Components.Material.Key "Material"|"Alpha.Material.v1"]=]
               "---@field scaleU number"
               [=[---@alias Alpha.Components.Rectangle.Key "Rectangle"|"Alpha.Rectangle.v1"]=]
               [=[---@alias Alpha.Components.OrbitMotion.Key "OrbitMotion"]=]
               [=[---@alias Alpha.Components.Glow.Key "Glow"]=]
               [=[---@alias Alpha.Components.Shimmer.Key "Shimmer"]=]
               "---@field phase number"
               [=[---@alias Alpha.Components.Camera3D.Key "Camera3D"|"Alpha.Camera3D.v1"]=]
               [=[---@alias Alpha.Components.MeshRenderer.Key "MeshRenderer"|"Alpha.MeshRenderer.v1"]=]
               "---@field model string" "---@field verticalFov number"
               "---@field postProcessing boolean"
               "function object:setEffectEnabled(name, enabled)"
               "function object:setEffectParams(name, x, y, z, w)"
               "function object:setVec3(name, x, y, z)"
               "function object:setFloat(name, x)"
               "function object:setRow(name, row, x)"
               "function object:setDepth(test, write)"
               "function object:addVariant(path, feature)"
               "function object:append(name, x)"
               "function object:setTexture(name, path)"
               "function object:addTriangle("
               "---@overload fun(self: Alpha.Self, name: Alpha.Components.Orbit.Key): Alpha.Components.Orbit?"
               "---@overload fun(name: Alpha.Components.Orbit.Key): Alpha.Components.Orbit?"
               "---@field speed number")
        string(REGEX MATCH "---@alias Alpha[.]ComponentName [^\n]+" names "${engine}")
        foreach(component IN ITEMS Camera3D Drawable Glow GraphicsProfile Material MeshRenderer Rectangle RenderLayer VertexAttributes)
            expect(names "|Alpha.Components.${component}.Key")
            expect(engine "---@overload fun(name: Alpha.Components.${component}.Key): Alpha.Components.${component}?")
        endforeach()
        expect(scripts "function cpp.motion.oscillate(center, amplitude, phase)" "---@param phase number")
    endif()
else()
    expect(engine "Alpha.Components.Health" "---@field current number" "function object:damage(amount)"
           "---@param amount number" "Test.Profile.v1" "Alpha.Components.Profile?")
    expect(scripts "cpp.game.Mode" "Active = 7" "---@overload fun(id: integer): Alpha.Native.game.Actor"
           "function cpp.game.Actor.new(id)" "function cpp.game.Actor.active(mode)"
           "function object:value()" "function cpp.game.score(" "---@overload fun(points: integer): integer"
           "---@param name string" "function cpp.game.label(name)")
    if(scripts MATCHES "secret|id_")
        message(FATAL_ERROR "Private members must not appear in LuaLS")
    endif()
endif()

find_program(LUAJIT luajit NO_CMAKE_FIND_ROOT_PATH)
if(LUAJIT)
    execute_process(COMMAND "${LUAJIT}" -e "assert(loadfile('AlphaEngine.lua')) assert(loadfile('GameScripts.lua'))"
                    WORKING_DIRECTORY "${HINTS}" COMMAND_ERROR_IS_FATAL ANY)
endif()
