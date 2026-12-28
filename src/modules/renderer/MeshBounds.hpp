#pragma once

#include "RenderTypes.hpp"
#include <limits>

namespace Alpha::Engine::Render {

// Local-space bounds are rebuilt once per model revision. The upper bound
// for W and lower bounds for |X|, |Y| keep intersecting boxes visible.
class MeshBounds {
    struct Axis {
        float center{}, radius{};
    };
    std::array<Axis, 3> axes_{};
    bool valid_{};

    Axis interval(const std::array<float, 4>& row) const {
        Axis result{row[3]};
        for (unsigned i = 0; i < 3; ++i) {
            result.center += row[i] * axes_[i].center;
            result.radius += std::abs(row[i]) * axes_[i].radius;
        }
        return result;
    }

public:
    bool valid() const { return valid_; }
    Vec3 center() const { return {axes_[0].center,axes_[1].center,axes_[2].center}; }
    Vec3 half() const { return {axes_[0].radius,axes_[1].radius,axes_[2].radius}; }

    void update(const Model& model) {
        valid_ = false;
        if (!model.vertices.size()) return;
        constexpr float inf = std::numeric_limits<float>::infinity();
        std::array<float, 3> low{inf,inf,inf}, high{-inf,-inf,-inf};
        for (const auto& v : model.vertices) {
            const std::array p{v.x, v.y, v.z};
            for (unsigned i = 0; i < 3; ++i) {
                if (!std::isfinite(p[i])) return;
                low[i] = std::min(low[i], p[i]);
                high[i] = std::max(high[i], p[i]);
            }
        }
        for (unsigned i = 0; i < 3; ++i)
            axes_[i] = {low[i]*.5f + high[i]*.5f, high[i]*.5f - low[i]*.5f};
        valid_ = true;
    }

    float minimumAspect(const MeshDraw& mesh) const {
        if (!valid_ || mesh.screen) return 0;
        const auto w = interval(mesh.rowW);
        const auto y = interval(mesh.rowY);
        const auto x = interval(mesh.rowX);
        const float margin = 1.e-5f * (1.f + std::abs(w.center) + w.radius + x.radius + y.radius);
        const float maximumW = w.center + w.radius + margin;
        if (maximumW < .05f || std::abs(y.center) - y.radius > maximumW)
            return std::numeric_limits<float>::infinity();
        return std::max(0.f, (std::abs(x.center) - x.radius - margin) / maximumW);
    }
};

}
