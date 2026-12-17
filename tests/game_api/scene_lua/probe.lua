local transform = self:getComponent("Transform")
state.ticks = 0

function Update(dt)
    state.ticks = state.ticks + 1
    transform.position.z = state.ticks
end
