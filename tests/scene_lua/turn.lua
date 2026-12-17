local rotation = self.getComponent("Transform").rotation

function Update(dt)
    rotation.x = rotation.x + dt
end

function OnDestroy()
    rotation.y = rotation.y + 1
end
