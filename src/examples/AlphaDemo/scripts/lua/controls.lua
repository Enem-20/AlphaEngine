function Update()
    if not engine.Input then return end
    local pressed = engine.Input.isKeyPressed
    local dx = (pressed(Key.Right) and 1 or 0) - (pressed(Key.Left) and 1 or 0)
    local dy = (pressed(Key.Down) and 1 or 0) - (pressed(Key.Up) and 1 or 0)
    if dx == 0 and dy == 0 then return end

    local step = 20 * engine.settings().controls.sensitivity
    local x, y, z = self.position()
    self.setPosition(x + dx * step, y + dy * step, z)
end
