local memory = self.state
local position = self:getComponent("Transform").position
function Awake() memory.ticks = 0 end
function Start() memory.started = (memory.started or 0) + 1 end
function OnEnable() memory.wakes = (memory.wakes or 0) + 1 end
function Update()
    memory.ticks = memory.ticks + 1
    position.x, position.y, position.z = memory.ticks, memory.started, memory.wakes
end
