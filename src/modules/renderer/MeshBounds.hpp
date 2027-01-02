#pragma once

#include "RenderTypes.hpp"
#include <Alpha/Engine/StaticMeshLod.hpp>
#include <limits>

namespace Alpha::Engine::Render {

// Local-space bounds are rebuilt once per model revision. The upper bound
// for W and lower bounds for |X|, |Y| keep intersecting boxes visible.
class MeshBounds {
    Vec3 center_{}, half_{};
    bool valid_{}, centered_{};

public:
    bool valid() const { return valid_; }
    bool centered() const { return centered_; }
    Vec3 center() const { return center_; }
    Vec3 half() const { return half_; }

    void update(const Model& model) {
        const auto [c, h, valid] = StaticMeshLod::bounds(model.vertices);
        center_ = c;
        half_ = h;
        valid_ = valid;
        centered_ = !c.x && !c.y && !c.z;
    }

    // The projected half-extents are translation invariant. Instances with
    // a shared basis can reuse them for both the frustum and skyline tests.
    struct Radii {
        float x, y, w;

        float aspect(Vec3 position, bool* small, float pivot = 0) const {
            if (small) {
                const float limit = (position.z - w) * .125f;
                *small = limit > 0 && w <= limit && x <= limit && y <= limit;
            }
            const float margin = 1.e-5f * (1.f + std::abs(position.z) + w + x + y + pivot);
            const float maximumW = position.z + w + margin;
            if (maximumW < .05f || std::abs(position.y) - y > maximumW)
                return std::numeric_limits<float>::infinity();
            return std::max(0.f, (std::abs(position.x) - x - margin) / maximumW);
        }
    };

    Radii radii(const MeshDraw& mesh) const {
        auto radius = [&](const auto& row) {
            return std::abs(row[0]) * half_.x + std::abs(row[1]) * half_.y + std::abs(row[2]) * half_.z;
        };
        return {radius(mesh.rowX), radius(mesh.rowY), radius(mesh.rowW)};
    }

    float minimumAspect(const MeshDraw& mesh, bool* small = nullptr) const {
        if (!valid_ || mesh.screen) return 0;
        const auto extent = radii(mesh);
        if (centered_) return extent.aspect({mesh.rowX[3],mesh.rowY[3],mesh.rowW[3]}, small);
        // A distant pivot can cancel the translation almost exactly.
        // Account for the magnitudes before cancellation.
        float pivot{};
        auto axis = [&](const auto& row) {
            const auto x = row[0] * center_.x, y = row[1] * center_.y, z = row[2] * center_.z;
            pivot += std::abs(row[3]) + std::abs(x) + std::abs(y) + std::abs(z);
            return row[3] + x + y + z;
        };
        const Vec3 position{axis(mesh.rowX), axis(mesh.rowY), axis(mesh.rowW)};
        if (!std::isfinite(pivot)) return 0;
        return extent.aspect(position, small, pivot);
    }
};

}
