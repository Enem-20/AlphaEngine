function Start()
    local wall = assert(ctx.getComponent("Material"))
    wall.shader = "shaders/receiver.slang"
    wall.blend = "opaque"
    assert(wall:setVec3("lightPosition", 2.6, 3.4, 5))
    assert(wall:setVec3("wallColor", 0.23, 0.46, 0.69))
    assert(wall:setFloat("softness", 0.002))
end
