local host = ui:findObject(65536)
local api = host:getComponent("Editor")
local brush = host:getComponent("Brush")
local root, drag
editor = {state=api,camera=host:getComponent("Camera")}

function editor:run(action) api.command=action end
function editor:log(message) api.log=message end
local function display(value)
    local name=type(value)
    if name=="string" or name=="number" then return value.."" end
    if name=="boolean" then return value and "true" or "false" end
    return name
end
function print(first,...)
    local message=display(first)
    local rest={...}
    for i=1,#rest do message=message.."  "..display(rest[i]) end
    editor:log(message)
end
function editor:replaceCode(text) api.replaceCode=text end
function editor:open(path) api.open=path end
function editor:history(kind)
    api.type=kind or "Scene"
    local info={head=api.head, saved=api.savedId}
    for i=1,api.historySize do
        api.slot=i
        info[i]={id=api.historyId,parent=api.parentId,label=api.revision}
    end
    return info
end
function editor:checkout(id,kind) api.type=kind or "Scene" api.checkout=id end
function editor:describe(label) api.label=label end
function editor:select(index) api.selection=index or 0 end
function editor:scene(index) api.slot=index return api.sceneAt end
function editor:file(index) api.slot=index return api.fileAt end
function editor:componentType(index) api.slot=index return api.typeAt end
function editor:key(name) api.type=name return api.keyPressed end
function editor:held(name) api.type=name return api.keyDown end

local function entry(index)
    index=index or api.selection
    if index>0 and index<=api.count and index%1==0 then return ui:findObject(65536+index) end
end
function editor:object(index)
    local obj=entry(index)
    if obj then return obj:getComponent("Object") end
end
function editor:setParent(child,parent)
    self:object(child).parent=parent or 0
end
function editor:childAt(slot,index)
    api.slot=slot
    return self:object(index).childAt
end
function editor:newObject(name,parent)
    api.newObject=name or ""
    if parent then self:setParent(api.selection,parent) end
    return self:object()
end
function editor:component(name,index)
    local obj=entry(index)
    if obj then return obj:getComponent("C:"..name) end
end
function editor:addComponent(name,index,model)
    api.index=index or api.selection
    api.label="Add "..name
    if name=="MeshRenderer" and model then api.addMesh=model else api.add=name end
    return self:component(name,index)
end
function editor:removeComponent(name,index)
    api.index=index or api.selection
    api.label="Remove "..name
    api.remove=name
end
function editor:componentAt(slot,index)
    api.slot=slot
    local obj=self:object(index)
    if obj then return obj.componentType end
end
function editor:fieldAt(component,slot)
    api.slot=slot
    return component.fieldName
end

local function resolve(value)
    if type(value)=="function" then return value(editor) end
    return value
end
local function emit(kind,x,y,w,h,text,color,active,enabled,center)
    brush.x=x
    brush.y=y
    brush.w=w
    brush.h=h
    brush.text=text or ""
    brush.color=color or -1
    brush.active=active or false
    brush.enabled=enabled~=false
    brush.center=center or false
    api.emit=kind
end
function editor:button(x,y,w,h,text,active,enabled,color)
    emit("Button",x,y,w,h,text,color,active,enabled)
    return api.clicked
end
function editor:label(x,y,w,h,text,color,center) emit("Label",x,y,w,h,text,color,false,true,center) end
function editor:fill(x,y,w,h,color) emit("Fill",x,y,w,h,"",color) end
function editor:outline(x,y,w,h,color) emit("Outline",x,y,w,h,"",color) end
function editor:panel(name,x,y,w,h,header) emit(name,x,y,w,h,"",nil,false,header) end
function editor:field(id,x,y,w,h,value)
    emit("Field",x,y,w,h,id)
    if api.clicked then api.focus=id api.draft=value.."" end
    local focused=api.focus==id
    self:fill(x,y,w,h,0x221f1d)
    self:outline(x,y,w,h,focused and 0xc99c78 or 0x1c1a19)
    self:label(x+6,y,w-10,h,focused and (api.draft.."|") or value.."")
    if api.submitted==id then return api.answer end
end
function editor:layout(tree)
    assert(type(tree)=="table" and not root,"Expected one editor layout")
    local dock,profiler,terminal,debugPane
    local function scan(n,depth)
        assert(depth<32,"Invalid editor layout")
        if n.kind=="Profiler" then profiler=true end
        if n.kind=="Debug" then debugPane=true end
        if n.kind=="Terminal" then terminal=true end
        for i=1,#n do
            if n.kind=="Tabs" and n[i].kind=="Console" then dock=n end
            scan(n[i],depth+1)
        end
    end
    scan(tree,1)
    if dock and not terminal then dock[#dock+1]={kind="Terminal"} end
    if dock and not profiler then dock[#dock+1]={kind="Profiler"} end
    if dock and not debugPane then dock[#dock+1]={kind="Debug"} end
    root=tree
end

local function bound(n,minimum,maximum)
    if n<minimum then return minimum end
    if n>maximum then return maximum end
    return n
end
local function visible(n) return resolve(n.visible)~=false end
local function title(n) return resolve(n.text) or n.kind end
local shortTab={Console="Con",Output="Out",Terminal="Term",Profiler="Prof",Debug="Dbg",History="Hist"}
local function extent(n,horizontal)
    if horizontal then return n.dragWidth or resolve(n.width) end
    return n.dragHeight or resolve(n.height)
end
local paint
local function flow(n,x,y,w,h,depth)
    local horizontal=n.kind=="Row" or n.kind=="Toolbar"
    local total=horizontal and w or h
    local fixed,weights,amount=0,0,0
    local gap=resolve(n.gap) or (n.split and 4 or 0)
    for i=1,#n do
        local child=n[i]
        child.show=visible(child)
        if child.show then
            amount=amount+1
            child.span=extent(child,horizontal)
            if child.span then fixed=fixed+child.span else weights=weights+(child.weight or 1) end
        end
    end
    local available=bound(total-(amount-1)*gap,0,total)
    local factor=fixed>available and available/fixed or 1
    local unit=weights>0 and bound(available-fixed,0,total)/weights or 0
    local pos,prev,previous=0
    for i=1,#n do
        local child=n[i]
        if child.show then
            local size=child.span and child.span*factor or unit*(child.weight or 1)
            if prev and n.split then
                local px=horizontal and (x+pos-gap) or x
                local py=horizontal and y or (y+pos-gap)
                local axis=horizontal and api.mouseX or api.mouseY
                emit("Divider",px,py,horizontal and gap or w,horizontal and h or gap)
                if api.clicked then
                    drag={node=child,axis=axis,before=previous,after=size}
                end
                if drag and drag.node==child then
                    api.dragging=true
                    local dx=bound(axis-drag.axis,(prev.min or 80)-drag.before,drag.after-(child.min or 80))
                    local function resize(item,span)
                        if horizontal then item.dragWidth=span else item.dragHeight=span end
                    end
                    if prev.span or not child.span then resize(prev,drag.before+dx) end
                    if child.span then resize(child,drag.after-dx) end
                end
            end
            if horizontal then paint(child,x+pos,y,size,h,depth+1)
            else paint(child,x,y+pos,w,size,depth+1) end
            pos=pos+size+gap
            prev,previous=child,size
        end
    end
end
paint=function(n,x,y,w,h,depth)
    assert(depth<32 and n.kind,"Invalid editor layout")
    if w<1 or h<1 then return end
    local kind=n.kind
    local background=resolve(n.background)
    if background then editor:fill(x,y,w,h,background) end
    local pad=n.padding or 0
    x,y,w,h=x+pad,y+pad,w-2*pad,h-2*pad
    if kind=="Row" or kind=="Column" or kind=="Panel" or (kind=="Toolbar" and #n>0) then
        flow(n,x,y,w,h,depth)
    elseif kind=="Tabs" then
        local left=x
        local current=n.active or 1
        local dock,console,terminal,requested
        local hidden={Console=api.hideConsole,Output=api.hideOutput,Terminal=api.hideTerminal}
        local total=0
        local saved=api.dockTab
        for i=1,#n do
            local c=n[i]
            if c.kind=="Console" then dock=true end
            c.show=visible(c) and not hidden[c.kind]
            if c.show then
                if c.kind=="Console" then console=i end
                if c.kind=="Terminal" then terminal=i end
                if c.kind==saved then requested=i end
                total=total+(c.tabWidth or 85)+2
            end
        end
        local function neighbor(index)
            for distance=1,#n do
                if n[index-distance] and n[index-distance].show then return index-distance end
                if n[index+distance] and n[index+distance].show then return index+distance end
            end
            return 0
        end
        if dock then editor:panel("DockArea",x,y,w,h) end
        if dock and requested and (not n.active or api.dockRequested) then current=requested end
        if terminal then
            api.terminalDock=true
            if api.terminalToggle then
                current=current==terminal and (console or neighbor(terminal)) or terminal
            end
        end
        local factor=total>w and w/total or 1
        if not n[current] or not n[current].show then current=neighbor(current) end
        for i=1,#n do
            local c=n[i]
            if c.show then
                if current==0 then current=i end
                local span=((c.tabWidth or 85)+2)*factor
                local caption=span<63 and not c.text and shortTab[c.kind] or title(c)
                if editor:button(left,y,span-2,24,caption,current==i) then current=i end
                if c.kind=="Console" or c.kind=="Output" or c.kind=="Terminal" then
                    api.dockTitle=c.kind
                end
                left=left+span
            end
        end
        if current>0 then
            n.active=current
            if dock then api.dockTab=n[current].kind end
            paint(n[current],x,y+26,w,h-26,depth+1)
        end
    elseif kind=="Button" then
        if editor:button(x,y,w,h,title(n),resolve(n.active),resolve(n.enabled),resolve(n.color)) then
            if n.action then editor:run(n.action) end
            if n.onClick then n.onClick(editor) end
        end
    elseif kind=="Field" then
        local value=editor:field(n.id,x,y,w,h,resolve(n.value) or "")
        if value and n.onChange then n.onChange(value) end
    elseif kind=="Label" then editor:label(x,y,w,h,title(n),resolve(n.color),n.center)
    elseif kind=="Custom" then n.draw(editor,x,y,w,h)
    elseif kind~="Space" then editor:panel(kind,x,y,w,h,n.header) end
end
local function editorFrame(dt,update)
    if not api.down then drag=nil end
    if root then
        if root.retain and not Draw and not update then
            api.retain=true
        end
        paint(root,0,0,api.width,api.height,1)
    end
    if Draw then Draw(editor,api.width,api.height,dt) end
end
