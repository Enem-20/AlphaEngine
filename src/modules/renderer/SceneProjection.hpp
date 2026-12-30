#pragma once
#include "SceneViews.hpp"
#include <Alpha/Contracts/RenderFrame.hpp>
#include <cmath>
#include <numbers>

namespace Alpha::Engine::Render {

// The projection used by mesh submission and inverse mapping of object-space shader inputs.
struct SceneProjection {
    using Axes = std::array<Vec3, 3>;
    static constexpr float degrees = std::numbers::pi_v<float> / 180.f;

    static Axes rotation(Vec3 euler) {
        if (!euler.x && !euler.y && !euler.z)
            return {Vec3{1,0,0}, Vec3{0,1,0}, Vec3{0,0,1}};
        const float x = euler.x * degrees, y = euler.y * degrees, z = euler.z * degrees;
        const float cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
        const float sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
        return {Vec3{cz*cy, sz*cy, -sy},
                Vec3{cz*sy*sx - sz*cx, sz*sy*sx + cz*cx, cy*sx},
                Vec3{cz*sy*cx + sz*sx, sz*sy*cx - cz*sx, cy*cx}};
    }

    Axes axes;
    Vec3 eye;
    float focal;
    static SceneProjection from(Vec3 position, Vec3 angles, float fov) {
        const auto focal = fov > 0.f && fov < 180.f ? 1.f / std::tan(fov * degrees * .5f) : 0.f;
        return {rotation(angles), position, focal};
    }
};

struct SceneProjections {
    SceneProjection main{};
    std::vector<SceneProjection> cameras;
    RenderFrame::MeshViewport viewport{};
    const SceneProjection& camera(std::size_t slot) const noexcept {
        return slot < cameras.size() ? cameras[slot] : main;
    }
    void resolve(SceneViews& views, std::span<const ScenePass> passes, const SceneViews::Camera* choice,
                 bool visible, RenderFrame::MeshViewport view) {
        viewport = view;
        const auto fallback = SceneViews::Camera{0, {}, Transform{.position = {0, 0, 5}, .rotation = {}}, {}};
        const auto& selected = choice ? *choice : fallback;
        main = SceneProjection::from(selected.transform.position, selected.transform.rotation, selected.settings.verticalFov);
        cameras.clear();
        views.resolve(passes, choice, [&](std::size_t i, const GraphCamera& lens) {
            if (!visible) return;
            if (cameras.empty()) cameras.resize(passes.size(), main);
            cameras[i] = SceneProjection::from(lens.position, lens.rotation, lens.verticalFov);
        });
    }
};
}
