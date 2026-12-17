local transform = self:getComponent("Transform")
local pilot = self:getComponent("Pilot")
state.angle = 0

function Update(dt)
    local response = pilot and pilot.response or 8
    state.angle = state.angle + (transform.rotation.z - state.angle) * (response * dt)
    transform.rotation.z = state.angle
end
