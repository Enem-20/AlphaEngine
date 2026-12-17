function Start()
    local label = assert(ctx.getComponent("Text"))
    assert(label.text == "initial")
    label.text = string.format("%.0f FPS", 59.9)
    local wall = assert(self:getComponent("Material"))
    wall.shader = "shaders/receiver.slang"
    wall.blend = "opaque"
    assert(wall:setVec3("lightPosition", 2.6, 3.4, 5))
    assert(wall.setFloat("softness", .002))
end
