local next = ...
local sources, bindings, events = {}, {}, {}
local evaluating, mounted

function ui:state(initial)
    local kind = type(initial)
    assert(kind == "string" or kind == "number" or kind == "boolean", "Expected a scalar UI state")
    local state, watchers = {}, {}
    sources[state] = watchers
    function state:get()
        assert(not evaluating or evaluating[self], "Undeclared binding dependency")
        return initial
    end
    function state:set(value)
        assert(not evaluating, "A binding cannot change UI state")
        assert(type(value) == kind, "UI state type mismatch")
        if initial == value then return end
        initial = value
        for i = 1, #watchers do watchers[i]() end
    end
    return state
end

function ui:bind(deps, compute)
    assert(type(deps) == "table" and type(compute) == "function", "Expected explicit dependencies and a function")
    if sources[deps] then deps = {deps} end
    local allowed, binding = {}, {}
    for i = 1, #deps do
        local source = deps[i]
        assert(sources[source] and not allowed[source], "Invalid or duplicate UI dependency")
        allowed[source] = true
    end
    assert(#deps > 0, "Missing UI dependency")
    bindings[binding] = function(component, key)
        local function update()
            evaluating = allowed
            local value = compute()
            evaluating = nil
            component[key] = value
        end
        for source in next, allowed do
            local watchers = sources[source]
            watchers[#watchers + 1] = update
        end
        update()
    end
    return binding
end

local names
local register = ui.name
if register then
    function ui:name(object, key)
        if not register(self, object, key) then return false end
        names = names or {}
        names[key] = object
        return true
    end
end
function ui:widget(id, key)
    if key ~= nil then return self:findObject(id, key) end
    return names and names[id]
end

local function node(spec, parent, depth, theme, direct, inherited)
    assert(depth < 32 and type(spec) == "table" and spec.kind, "Invalid UI tree")
    local kind = spec.kind
    assert(spec.size == nil or spec.fontSize == nil, "Duplicate UI text size")
    local rootOnly = kind == "Canvas" or kind == "Column"
    local adaptive = kind == "Row" or kind == "Grid" or kind == "Flow"
    assert(adaptive or rootOnly == (not parent), "Invalid UI root")
    local object = ui:createObject()
    if spec.screen ~= nil then
        assert(not parent and ui.publish and ui:publish(spec.screen), "Invalid or duplicate screen name")
    end
    local item = object:addComponent(kind)
    if not rootOnly then
        local rect = kind == "RectTransform" and item or object:addComponent("RectTransform")
        if parent then rect.parent = parent.id end
    end
    for key, value in next, spec do
        if type(key) == "number" then
            assert(key >= 1 and key <= #spec and key % 1 == 0, "Invalid child index")
        elseif key == "id" then
            names = names or {}
            assert(type(value) == "string" and value ~= "" and not names[value], "Invalid or duplicate UI id")
            assert(not register or register(ui, object, value), "Invalid UI name")
            names[value] = object
        elseif key == "onClick" or key == "onChange" then
            assert(type(value) == "function", "Expected an event handler")
            if key == "onClick" then
                assert(kind == "Button", "onClick requires Button")
                events[#events + 1] = function()
                    if item.clicked then value(object) end
                end
            else
                assert(kind == "Slider", "onChange requires Slider")
                local last
                events[#events + 1] = function()
                    local current = item.value
                    if last ~= nil and last ~= current then value(current, object) end
                    last = current
                end
            end
        elseif key == "theme" then
            assert(not parent and type(value) == "string", "Expected a theme on the UI root")
        elseif key == "scope" then
            assert(value == "" or value == "Self" or value == "Subtree" or value == "Children" or
                value == "Descendants", "Invalid widget style scope")
        elseif key == "style" then
            assert(type(value) == "string", "Expected a widget style")
        elseif key ~= "kind" and key ~= "screen" then
            assert(type(key) == "string" and key ~= "parent", "Invalid UI property")
            local bind = bindings[value]
            if bind then bind(item, key) else item[key] = value end
        end
    end
    local current = direct
    direct = inherited
    local style, scope = spec.style, spec.scope
    if style and style ~= "" and style ~= "Inherit" then
        if scope == "Children" or scope == "Descendants" then
            item.checkTheme = style
        else
            current = style
        end
        if scope == "Subtree" or scope == "Descendants" then inherited = style end
        if scope == "Children" then direct = style else direct = inherited end
    end
    if current then
        if not parent and theme then item.checkTheme = theme end
        item.style = current
    elseif theme and theme ~= "" then
        item.theme = theme
    end
    for i = 1, #spec do node(spec[i], object, depth + 1, theme, direct, inherited) end
    return object
end

function ui:mount(root)
    assert(not mounted and not evaluating, "UI is already mounted")
    mounted = true
    return node(root, nil, 0, root.theme)
end

return function(update)
    if mounted and #events == 0 then return update end
    assert(update == nil or type(update) == "function", "Update must be a function")
    return function(dt)
        for i = 1, #events do events[i]() end
        if update then update(dt) end
    end
end
