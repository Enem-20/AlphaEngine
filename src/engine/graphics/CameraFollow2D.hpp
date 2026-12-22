#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>
#include <concepts>

namespace Alpha::Engine {
template <class T>
concept FollowSettings2D = requires(const T& data) {
    { data.mode } -> std::convertible_to<int>;
    { data.deadZone } -> std::convertible_to<float>;
};

struct CameraFollow2D {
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

    void follow(Point2D target, const FollowSettings2D auto& options, float dt) {
        float zone = std::clamp(float(options.deadZone), 0.f, 1.f);
        float weight = options.mode == 0 ? 1.f : std::min(1.f, 5 * dt);
        if (options.mode == 2) {
            Point2D d = target - centre;
            if (std::abs(d.x) <= zone * halfWidth && std::abs(d.y) <= zone * halfHeight)
                return;
            weight = std::min(1.f, dt);
        }
        centre = centre + (target - centre) * weight;
    }
};
}
