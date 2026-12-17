function Update(dt)
    local shimmer = self.getComponent("Shimmer")
    if shimmer then
        shimmer.phase = (shimmer.phase + dt * 1.6) % (2 * math.pi)
    end
end
