local Health = {
    current = 100,
    maximum = 100,
    alive = true,
    label = "hero"
}

function Health:damage(amount)
    self.current = math.max(0, self.current - amount)
end

function Health:Start()
    self.maximum = self.maximum + 1
end

function Health:Update(dt)
    self.current = self.current + 1
end

return Health
