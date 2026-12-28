local s = editor.state
local function edit() return not s.playing end
local function selected() return edit() and s.selection > 0 end

ui:mount(Canvas{})

editor:layout(Column{retain=true,
    Toolbar{height=38, padding=6, gap=4, background=0x303030,
        Label{text="AlphaEngine", width=110, center=true, visible=function() return s.width>=900 end},
        MenuBar{width=222},
        Space{},
        Button{text=function() return s.playing and "Stop" or "Play" end,
            width=60, action="TogglePlay", active=function() return s.playing end,
            enabled=function() return s.playing or not s.building end},
        Button{text="Pause", width=60, action="Pause",
            active=function() return s.paused end, enabled=function() return s.playing end},
        Button{text="Step", width=60, action="Step", enabled=function() return s.playing end},
        Space{},
        CodeNavigation{width=56, visible=function() return s.width>=680 end},
        Label{width=function() return s.width>=900 and 276 or 162 end,
            visible=function() return s.width>=680 end, center=true, text=function()
            if s.building then return "Building  /  "..s.project end
            if s.playing then return s.sceneName.."  /  Frame "..s.frame end
            return s.project
        end}
    },
    Row{split=true,
        Column{width=270, min=205, split=true,
            Hierarchy{min=155},
            Project{height=174, min=108}
        },
        Column{min=300, split=true,
            Scene{min=180, header=true},
            Tabs{height=174, min=105, background=0x303030,
                Console{},
                Output{},
                Terminal{},
                Profiler{},
                Debug{},
                History{},
                Panel{text="Tools", padding=8, gap=6,
                    Label{height=22, text=function()
                        local obj=editor:object()
                        return obj and obj.name or "No selection"
                    end},
                    Row{height=26, gap=5,
                        Button{text="+ Object", width=92, action="New", enabled=edit},
                        Button{text="Duplicate", width=94, action="Duplicate", enabled=selected},
                        Button{text="+ Health", width=88, enabled=selected, onClick=function()
                            editor:addComponent("Health")
                        end},
                        Button{text="Fit", width=60, action="Fit"},
                        Button{text="Example  F7", width=102, action="Example", enabled=edit},
                        Space{}
                    }
                }
            }
        },
        Inspector{width=function()
            if s.editing then return s.width*(s.wide and 0.62 or 0.4) end
            return 300
        end, min=240}
    },
    StatusBar{height=22}
})
