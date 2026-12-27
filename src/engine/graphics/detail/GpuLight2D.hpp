#pragma once

#include <Alpha/Engine/detail/LightPasses2D.hpp>
#include <Alpha/Engine/detail/LightTexture2D.hpp>

namespace Alpha::Engine::detail {
class GpuLight2D {
    LightTexture2D texture_;
    LightPasses2D passes_;
    ShadowBlock2D rays_;
    bool available_{}, active_{};

  public:
    bool select(Material material, const auto& runtime) {
        reset();
        available_ = passes_.select(std::move(material), runtime);
        return available_;
    }
    void reset() {
        available_ = active_ = false;
        texture_.invalidate();
    }
    bool active() const { return active_; }
    bool prepare(const CameraProjection2D& camera, const LightExposure2D& exposure,
                 unsigned cols, unsigned rows, const StaticLightGrid2D& grid, auto& overlay) {
        const auto& lamp = exposure.lantern;
        active_ = available_ && cols && rows && grid.matches(cols, rows) && !exposure.obstruction &&
                  lamp.cutoff <= -1 && lamp.polygon.empty() &&
                  passes_.update(camera, exposure, cols, rows, grid.fraction()) &&
                  rays_.update(exposure.shadows);
        if (!active_) {
            texture_.invalidate();
            return false;
        }
        texture_.update(grid, overlay);
        return true;
    }
    bool draw(GameFrame& frame, DrawCommand command, float time) const {
        if (!active_) return false;
        command.surface.components = rays_.bind(frame);
        return passes_.draw(frame, command, time);
    }
};
}
