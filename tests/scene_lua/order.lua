local rotation = self:getComponent("Transform").rotation

function Update(dt)
    rotation.x = rotation.x * 2
end
