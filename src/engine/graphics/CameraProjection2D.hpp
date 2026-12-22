#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>

namespace Alpha::Engine {
struct CameraProjection2D {
    Point2D centre{};
    float halfWidth{12}, halfHeight{8};

    float halfHeightAt(float z, float cameraZ, float verticalFov) const {
        if (verticalFov <= 0)
            return halfHeight;
        const float angle = std::min(verticalFov, 179.f) * .00872664626f;
#if ALPHA_PS1
        return std::max(.001f, (z - cameraZ) * std::sin(angle) / std::cos(angle));
#else
        return std::max(.001f, (z - cameraZ) * std::tan(angle));
#endif
    }

    Point2D project(Point2D pos, float x, float y, float w, float h) const {
        return {x + w * .5f + (pos.x - centre.x) * w / (2 * halfWidth),
                y + h * .5f - (pos.y - centre.y) * h / (2 * halfHeight)};
    }

    Point2D projectAt(Point2D pos, float z, float cameraZ, float fov, float x, float y, float w,
                      float h) const {
        float unit = h / (2 * halfHeightAt(z, cameraZ, fov));
        return {x + w * .5f + (pos.x - centre.x) * unit, y + h * .5f - (pos.y - centre.y) * unit};
    }
};
}
