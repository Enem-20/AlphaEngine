local root
local ui = {}
function ui:mount(spec)
    assert(not root, "Only one UI root can be exported")
    root = spec
end
local env = {ui=ui, assert=assert, ipairs=ipairs, tonumber=tonumber, tostring=tostring,
             math={min=math.min,max=math.max,abs=math.abs,floor=math.floor}}
local function constructor(name)
    return function(spec)
        assert(type(spec)=="table" and not spec.type, "Expected widget properties")
        spec.type=name
        return spec
    end
end
setmetatable(env, {
    __index=function(_, key)
        assert(key:match("^[A-Z]%w*$"), "Unsupported global: "..key)
        return constructor(key)
    end,
    __newindex=function(_,key) error("Cannot export dynamic UI: "..key) end
})
local file = assert(io.open(arg[1],"rb"))
local code = file:read("*a")
file:close()
assert(code:byte(1)~=27, "Expected Lua source")
local run
if _VERSION=="Lua 5.1" then
    run=assert(loadstring(code,"ui"))
    setfenv(run,env)
else
    run=assert(load(code,"ui","t",env))
end
local function quote(s)
    return '"'..s:gsub('[%z\1-\31\\"]',function(c) return string.format("\\u%04x",c:byte()) end)..'"'
end
local count=0
local function encode(spec,depth)
    count=count+1
    assert(depth<32 and count<=4096 and type(spec)=="table" and type(spec.type)=="string","Invalid UI tree")
    local keys, fields, children = {}, {}, {}
    for k in pairs(spec) do
        if type(k)=="string" then
            assert(k~="children" and k~="parent" and k~="onClick" and k~="onChange","Unsupported UI property: "..k)
            keys[#keys+1]=k
        else
            assert(type(k)=="number" and k%1==0 and k>=1 and k<=#spec,"Invalid child index")
        end
    end
    table.sort(keys)
    for _,k in ipairs(keys) do
        local v=spec[k]
        local kind=type(v)
        assert(kind=="boolean" or kind=="string" or (kind=="number" and math.abs(v)<math.huge),
               "Cannot export dynamic property: "..k)
        fields[#fields+1]=quote(k)..":"..(kind=="string" and quote(v) or tostring(v))
    end
    for i=1,#spec do children[i]=encode(spec[i],depth+1) end
    if #children>0 then fields[#fields+1]='"children":['..table.concat(children,",")..']' end
    return "{"..table.concat(fields,",").."}"
end
debug.sethook(function() error("UI generation instruction limit exceeded") end,"",1000000)
local result=run()
debug.sethook()
io.write(encode(root or result,0))
