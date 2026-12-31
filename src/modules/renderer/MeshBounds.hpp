#pragma once

#include "RenderTypes.hpp"
#include <Alpha/Engine/StaticMeshLod.hpp>
#include <limits>

namespace Alpha::Engine::Render {

// Local-space bounds are rebuilt once per model revision. The upper bound
// for W and lower bounds for |X|, |Y| keep intersecting boxes visible.
class MeshBounds {
    struct Axis {
        float center{}, radius{};
    };
    std::array<Axis, 3> axes_{};
    bool valid_{}, centered_{};

    Axis interval(const std::array<float, 4>& row) const {
        Axis result{row[3]};
        if (!centered_)
            for (unsigned i=0; i<3; ++i) result.center += row[i] * axes_[i].center;
        for (unsigned i=0; i<3; ++i) result.radius += std::abs(row[i]) * axes_[i].radius;
        return result;
    }

public:
    bool valid() const { return valid_; }
    bool centered() const { return centered_; }
    Vec3 center() const { return {axes_[0].center,axes_[1].center,axes_[2].center}; }
    Vec3 half() const { return {axes_[0].radius,axes_[1].radius,axes_[2].radius}; }

    void update(const Model& model) {
        const auto [c, h, valid] = StaticMeshLod::bounds(model.vertices);
        axes_ = {Axis{c.x,h.x}, Axis{c.y,h.y}, Axis{c.z,h.z}};
        valid_ = valid;
        centered_ = !c.x && !c.y && !c.z;
    }

    float minimumAspect(const MeshDraw& mesh, bool* small = nullptr) const {
        if (!valid_ || mesh.screen) return 0;
        const auto w = interval(mesh.rowW);
        const auto y = interval(mesh.rowY);
        const auto x = interval(mesh.rowX);
        if (small) {
            // A distant pivot alone cannot qualify a large building for L3.
            // Reuse the same intervals as the frustum test.
            const float limit = (w.center - w.radius) * .125f;
            *small = limit > 0 && w.radius <= limit && x.radius <= limit && y.radius <= limit;
        }
        float magnitude = 1.f + std::abs(w.center) + w.radius + x.radius + y.radius;
        if (!centered_) {
            // A model with a distant local pivot can cancel the translation
            // almost exactly. Account for the terms before cancellation.
            for (const auto* row : {&mesh.rowX, &mesh.rowY, &mesh.rowW}) {
                magnitude += std::abs((*row)[3]);
                for (unsigned i=0; i<3; ++i) magnitude += std::abs((*row)[i] * axes_[i].center);
            }
            if (!std::isfinite(magnitude)) return 0;
        }
        const float margin = 1.e-5f * magnitude;
        const float maximumW = w.center + w.radius + margin;
        if (maximumW < .05f || std::abs(y.center) - y.radius > maximumW)
            return std::numeric_limits<float>::infinity();
        return std::max(0.f, (std::abs(x.center) - x.radius - margin) / maximumW);
    }
};

}
