local transform = self:getComponent("Transform")
if transform.position.x == 7 then
    error("restore test rejected scene")
end
