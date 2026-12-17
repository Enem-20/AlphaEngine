local t = self:getComponent("Transform")
local position = t.position
local pilot = self:getComponent("Pilot")
assert(self.id and t == self.getComponent("Transform"))
assert(pilot == self.getComponent("Pilot"))
assert(not self:getComponent("Missing"))
state.motion = {time = 0, label = "fly"}

function Awake()
    position.y = position.y + 1
end

function OnEnable()
    position.y = position.y + 10
end

function Start()
    position.y = position.y + 100
end

function Update(dt)
    assert(state.motion.label == "fly")
    state.motion.time = state.motion.time + dt
    position.x = state.motion.time
    if pilot then
        pilot.ticks = pilot.ticks + 1
        pilot.flying = not pilot.flying
    end
end

function OnDisable()
    position.y = position.y + 1000
end

function OnDestroy()
    position.y = position.y + 10000
end
