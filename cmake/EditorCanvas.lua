local file=assert(io.open(arg[1],"rb"))
local code=file:read("*a")
file:close()
assert(code:byte(1)~=27,"Expected Lua source")
if _VERSION=="Lua 5.1" then assert(loadstring(code,"layout")) else assert(load(code,"layout","t",{})) end

local tokens={}
local pos=1
while pos<=#code do
    local start=pos
    local c=code:sub(pos,pos)
    local comment=code:sub(pos,pos+1)=="--"
    local equals=code:match("^%[(=*)%[",pos+(comment and 2 or 0))
    if equals then
        local _,last=code:find("]"..equals.."]",pos+(comment and 2 or 0)+#equals+2,true)
        pos=assert(last,"Unterminated long string")+1
    elseif comment then
        pos=code:find("[\r\n]",pos) or #code+1
    elseif c=='"' or c=="'" then
        pos=pos+1
        while pos<=#code and code:sub(pos,pos)~=c do
            pos=pos+(code:sub(pos,pos)=="\\" and 2 or 1)
        end
        pos=pos+1
    else
        local word=code:match("^[%w_]+",pos)
        pos=pos+(word and #word or 1)
    end
    if not comment and not c:match("%s") then
        tokens[#tokens+1]={text=code:sub(start,pos-1),start=start,stop=pos-1}
    end
end

local function quote(s)
    return '"'..s:gsub('[%z\1-\31\\"]',function(c) return string.format("\\u%04x",c:byte()) end)..'"'
end
local i=1
local function at(n) return tokens[i+(n or 0)] and tokens[i+(n or 0)].text end
local function take(expected)
    assert(at()==expected,"Expected "..expected.." near token "..i)
    i=i+1
end
local function value()
    local start=i
    local depth=0
    while at() do
        local t=at()
        if depth==0 and (t=="," or t==";" or t=="}") then break end
        if t=="(" or t=="{" or t=="[" or t=="function" or t=="if" or t=="do" or t=="repeat" then
            depth=depth+1
        elseif t==")" or t=="}" or t=="]" or t=="end" or t=="until" then
            depth=depth-1
        end
        i=i+1
    end
    assert(i>start and depth==0,"Unbalanced UI property")
    local text=code:sub(tokens[start].start,tokens[i-1].stop)
    if text=="true" or text=="false" then return text end
    if tonumber(text) and math.abs(tonumber(text))<math.huge then return tostring(tonumber(text)) end
    if i==start+1 and text:match("^[\"']") and not text:find("\\",1,true) then return quote(text:sub(2,-2)) end
    return '{"lua":'..quote(text)..'}'
end
local function node(depth)
    assert(depth<32 and at():match("^[A-Z][%w_]*$"),"Expected a widget constructor")
    local name=at()
    i=i+1
    take("{")
    local fields,children,keys={},{},{}
    while at()~="}" do
        if at(1)=="{" then
            children[#children+1]=node(depth+1)
        else
            local key=at()
            assert(key and key:match("^[%a_][%w_]*$") and not keys[key],"Invalid or duplicate widget field")
            keys[key]=true
            i=i+1
            take("=")
            fields[#fields+1]=quote(key)..":"..value()
        end
        if at()=="," or at()==";" then i=i+1 end
    end
    take("}")
    return '{"type":'..quote(name)..',"properties":{'..table.concat(fields,",")..'},"children":['..table.concat(children,",")..']}'
end
local blocks={}
local start=1
local found=false
while at() do
    if ((at()=="editor" and at(2)=="layout") or (at()=="ui" and at(2)=="mount")) and
        at(1)==":" and at(3)=="(" and at(5)=="{" then
        local call=at()..":"..at(2)
        blocks[#blocks+1]='{"lua":'..quote(code:sub(start,tokens[i].start-1))..'}'
        i=i+4
        blocks[#blocks+1]='{"call":'..quote(call)..',"root":'..node(0)..'}'
        take(")")
        start=tokens[i-1].stop+1
        found=found or call=="editor:layout"
    else
        i=i+1
    end
end
assert(found,"Expected editor:layout(Column{...})")
blocks[#blocks+1]='{"lua":'..quote(code:sub(start))..'}'
io.write('{"type":"EditorUI","blocks":['..table.concat(blocks,",")..']}')
