local state = self.state
state.elapsed = state.elapsed or 0
local speed = 2
local oscillate = cpp.motion and cpp.motion.oscillate
if not oscillate then
    oscillate = function(center, amplitude, phase)
        return center + amplitude * math.sin(phase)
    end
end

function Update(dt)
    state.elapsed = state.elapsed + dt
    local size = oscillate(1, 0.18, speed * state.elapsed)
    self.setScale(size, size, 1)
    self.setRotation(0, 0, oscillate(45, 30, state.elapsed))
end
