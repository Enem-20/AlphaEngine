local s = editor.state

local function add()
    local obj = editor:newObject("Probe")
    obj.x = 180
    obj.y = 116
    editor:addComponent("Health").hp = 65
    editor.camera.zoom = 1.3
    editor:describe("Create Probe")
end

local function health()
    return editor:component("Health")
end

local function bar(e, x, y, w, h)
    local hp = health()
    if not hp then return end
    local fraction = hp.hp / 100
    if fraction < 0 then fraction = 0 end
    if fraction > 1 then fraction = 1 end
    e:fill(x, y, w, h, 0x1f2122)
    e:fill(x, y, w*fraction, h, 0x397c65)
    e:label(x, y, w, h, hp.hp.." / 100", 0xffffff, true)
end

editor:layout(Row{split=true,
    Column{width=320, min=245,
        Panel{height=246, background=0x28333f, padding=12, gap=6,
            Label{height=22, text="Custom inspector"},
            Button{height=25, text="Create Probe", onClick=add,
                enabled=function() return not s.playing end},
            Label{height=20, text=function()
                local obj = editor:object()
                return obj and obj.name or "Nothing selected"
            end},
            Field{height=23, id="Life",
                visible=function() return health()~=nil and not s.playing end,
                value=function() return health().hp end,
                onChange=function(value)
                    if value~="" then
                        health().hp = value+0
                        editor:describe("Edit health")
                    end
                end},
            Custom{height=25, draw=bar},
            Button{height=25, text="F7   Return to workspace", action="Example"}
        },
        History{}
    },
    Column{split=true, min=260,
        Scene{header=false, min=160},
        Project{height=180, min=110}
    },
    Hierarchy{width=245, min=210}
})
