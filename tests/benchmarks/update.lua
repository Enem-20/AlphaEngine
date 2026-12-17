local steps = tonumber(self.name)
local ticks = 0

function Update(dt)
    ticks = ticks + 1
    local value = self.id
    for i = 1, steps do
        value = value * 0.999 + i * dt
    end
    self.setPosition(self.id, ticks, value)
end
