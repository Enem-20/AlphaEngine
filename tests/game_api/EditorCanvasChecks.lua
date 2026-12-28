local function check(path)
    local state={playing=false,building=false,selection=0,width=1000,editing=false,grid=false}
    local widgets,health={},false
    local env={editor={state=state},ui={}}
    function env.ui:mount(canvas) assert(canvas==widgets.Canvas and canvas.accent==nil) end
    function env.editor:layout(root) assert(root.retain) end
    function env.editor:addComponent(name) health=name=="Health" end
    function env.editor:object() return state.selection>0 and {name="Test"} end
    setmetatable(env,{__index=function(_,name)
        return function(node)
            widgets[node.action or node.text or name]=node
            return node
        end
    end})
    local chunk
    if _VERSION=="Lua 5.1" then
        chunk=assert(loadfile(path))
        setfenv(chunk,env)
    else
        chunk=assert(loadfile(path,"t",env))
    end
    chunk()
    assert(widgets.TogglePlay.text()=="Play" and widgets.MenuBar.width>0)
    assert(widgets.Profiler and widgets.Debug and widgets.AlphaEngine.visible())
    assert(not widgets.Duplicate.enabled() and widgets.Inspector.width()==300)
    state.selection=1
    assert(widgets.Duplicate.enabled())
    widgets["+ Health"].onClick()
    assert(health)
    state.editing=true
    assert(widgets.Inspector.width()==400)
    state.wide=true
    assert(widgets.Inspector.width()==620)
    state.building=true
    assert(not widgets.TogglePlay.enabled())
    state.playing=true
    assert(widgets.TogglePlay.text()=="Stop" and widgets.TogglePlay.enabled())
    assert(not widgets.Duplicate.enabled())
    state.width=680
    assert(not widgets.AlphaEngine.visible())
    state.paused=true
    assert(widgets.Pause.active())
end
for _,path in ipairs(arg) do check(path) end
