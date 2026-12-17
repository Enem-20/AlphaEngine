local state = self.state
state.elapsed, state.frames = 0, 0

function Update(dt)
    state.elapsed = state.elapsed + dt
    state.frames = state.frames + 1
    if state.elapsed < 0.3 then return end

    local label = self.getComponent("Text")
    if label then
        label.text = string.format("%.0f FPS", state.frames / state.elapsed)
    end
    state.elapsed, state.frames = 0, 0
end
