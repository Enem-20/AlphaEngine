local base = _G
local settingsDraft = ...
local function copy(value, memo)
    if type(value) ~= "table" then return value end
    if memo[value] then return memo[value] end
    local result = {}
    memo[value] = result
    for k, v in pairs(value) do result[k] = copy(v, memo) end
    local mt = getmetatable(value)
    if type(mt) == "table" then setmetatable(result, copy(mt, memo)) end
    return result
end

local function settings(native)
    local proxy, methods = {}, {}
    local submit, draft
    local function fields()
        if not draft then submit, draft = settingsDraft() end
        return draft
    end
    function methods.apply(...)
        local n = select("#", ...)
        if n ~= 0 and not (n == 1 and (...) == proxy) then return nil, "expected settings.apply()" end
        if not draft then return true end
        local ok, reason = pcall(submit, draft)
        if not ok then return nil, reason end
        return true
    end
    local function section(key)
        local document = fields()
        if document[key] ~= nil then return document end
        return document.game
    end
    local function read(_, key)
        if methods[key] then return methods[key] end
        local f = native[key]
        if not f then return section(key)[key] end
        methods[key] = function(...)
            if select(1, ...) == proxy then return f(select(2, ...)) end
            return f(...)
        end
        return methods[key]
    end
    local function write(_, key, value)
        if methods[key] or native[key] then error("read-only settings method: " .. key, 2) end
        section(key)[key] = value
    end
    return setmetatable(proxy, {__index = read, __newindex = write, __metatable = "settings"})
end

local function environment(self)
    local env = {self = self}
    env._G = env
    local imports = {}
    local cppRoot, engineRoot
    local function import(_, name)
        if name == "cpp" then
            if cppRoot ~= base.cpp then
                cppRoot = base.cpp
                imports.cpp = copy(cppRoot, {})
            end
            return imports.cpp
        elseif name == "engine" or name == "Engine" or name == "Key" then
            if engineRoot ~= base.engine then
                engineRoot = base.engine
                imports.engine = copy(engineRoot, {})
                local getSettings = imports.engine.settings
                if settingsDraft and getSettings then
                    imports.engine.settings = function(...) return settings(getSettings(...)) end
                end
            end
            if name == "Key" then return imports.engine.Key end
            return imports.engine
        end
        if imports[name] ~= nil then return imports[name] end
        if name == "ctx" then
            imports.ctx = {
                getComponent = self.getComponent,
                resources = function() return env.Resources end
            }
            return imports.ctx
        end
        local value = base[name]
        if type(value) == "table" then
            if name == "package" then
                value = {
                    path = package.path, cpath = package.cpath, config = package.config,
                    loaded = { _G = env }, preload = copy(package.preload, {}),
                    loaders = copy(package.loaders, {}), loadlib = package.loadlib,
                    searchpath = package.searchpath
                }
            else
                value = copy(value, {})
            end
            imports[name] = value
        end
        return value
    end
    setmetatable(env, {__index = import, __metatable = "script environment"})

    local loading = {}
    imports.require = function(name)
        local pkg = env.package
        local previous = pkg.loaded[name]
        if previous == loading then error("cyclic require: " .. name, 2) end
        if previous then return previous end
        if base[name] and package.loaded[name] == base[name] then
            pkg.loaded[name] = env[name]
            return env[name]
        end
        local loader = pkg.preload[name]
        if not loader then
            local path = package.searchpath(name, pkg.path)
            if path then
                loader = assert(loadfile(path))
                setfenv(loader, env)
            end
        end
        if not loader then
            local result = copy(require(name), {})
            pkg.loaded[name] = result
            return result
        end
        pkg.loaded[name] = loading
        local ok, result = pcall(loader, name)
        if not ok then pkg.loaded[name] = nil; error(result, 2) end
        if result ~= nil then pkg.loaded[name] = result end
        if pkg.loaded[name] == loading then pkg.loaded[name] = true end
        return pkg.loaded[name]
    end
    return env
end

local hidden = {
    _G = true, self = true, Awake = true, OnEnable = true, Start = true,
    Update = true, OnDisable = true, OnDestroy = true
}
local function component()
    local slot = {false}
    local methods = {}
    local proxy = {}
    local function current()
        if not slot[1] then error("Lua component unavailable", 3) end
        return slot[1]
    end
    local function read(_, name)
        if hidden[name] then return nil end
        local value = rawget(current(), name)
        if type(value) ~= "function" then return value end
        if not methods[name] then
            methods[name] = function(...)
                local f = rawget(current(), name)
                if type(f) ~= "function" then error("Lua method unavailable: " .. name, 2) end
                if select(1, ...) == proxy then return f(select(2, ...)) end
                return f(...)
            end
        end
        return methods[name]
    end
    local function write(_, name, value)
        local target = current()
        local field = rawget(target, name)
        if hidden[name] or field == nil or type(field) == "function" then
            error("unknown or read-only Lua field: " .. tostring(name), 2)
        end
        rawset(target, name, value)
    end
    slot[2] = setmetatable(proxy, {__index = read, __newindex = write, __metatable = "Lua component"})
    return slot
end

local function definition(source, path, schema, previous)
    local chunk = assert(loadstring(source, "@" .. path, "t"))
    setfenv(chunk, environment({}))
    local prototype = chunk()
    assert(type(prototype) == "table" and not getmetatable(prototype), path .. " must return a plain table")
    for key, kind in schema:gmatch("([%w_]+):(%a+);") do
        assert(type(prototype[key]) == kind, path .. ": incompatible field " .. key .. ", rebuild the game")
    end
    for key, value in pairs(prototype) do
        local kind = type(value)
        assert(type(key) == "string" and key:match("^[%a][%w_]*$"), path .. ": invalid field name")
        if hidden[key] then
            assert(kind == "function" and key ~= "self", path .. ": reserved field " .. key)
        end
        assert(kind == "function" or kind == "number" or kind == "boolean" or kind == "string",
               path .. ": unsupported field " .. key)
    end
    if previous then
        for key, value in pairs(previous) do
            if type(value) ~= "function" then
                assert(type(prototype[key]) == type(value), path .. ": incompatible field " .. key)
            end
        end
    end
    return prototype
end

return {environment, component, definition}
