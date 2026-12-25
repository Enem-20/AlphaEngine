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

local function node(spec, parent, depth)
    assert(depth < 32 and type(spec) == "table" and spec.kind, "Invalid UI tree")
    local kind = spec.kind
    assert((kind == "Canvas") == (not parent), "Canvas must be the root")
    local object = ui:createObject()
    local item = object:addComponent(kind)
    local rect, label
    if parent then
        rect = kind == "RectTransform" and item or object:addComponent("RectTransform")
        rect.parent = parent.id
    end
    for key, value in next, spec do
        if type(key) == "number" then
            assert(key >= 1 and key <= #spec and key % 1 == 0, "Invalid child index")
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
        elseif key ~= "kind" then
            assert(type(key) == "string" and key ~= "parent", "Invalid UI property")
            local component = item
            if item[key] == nil then
                if rect and rect[key] ~= nil then
                    component = rect
                elseif kind == "Button" and (key == "text" or key == "color" or key == "size" or key == "align" or key == "wrapText") then
                    label = label or object:addComponent("Label")
                    component = label
                else
                    error("Unknown property " .. kind .. "." .. key)
                end
            end
            local bind = bindings[value]
            if bind then bind(component, key) else component[key] = value end
        end
    end
    for i = 1, #spec do node(spec[i], object, depth + 1) end
    return object
end

function ui:mount(root)
    assert(not mounted and not evaluating, "UI is already mounted")
    mounted = true
    return node(root, nil, 1)
end

return function(update)
    if mounted and #events == 0 then return update end
    assert(update == nil or type(update) == "function", "Update must be a function")
    return function(dt)
        for i = 1, #events do events[i]() end
        if update then update(dt) end
    end
end
