#pragma once

#include <Alpha/Engine/detail/LightExposure2D.hpp>
#include <Alpha/Engine/detail/ShadowBlock2D.hpp>

namespace Alpha::Engine::detail {
class LightPasses2D {
    Material light_;

    static bool uniforms(Material& material, const CameraProjection2D& camera,
                         const LightExposure2D& exposure, float inverseTexel) {
        const auto& eye = exposure.eye;
        const auto& lamp = exposure.lantern;
        const auto& shadow = exposure.lanternShadow;
        const auto ambient = exposure.ambient;
        return material.setVec4(light::view, camera.centre.x, camera.centre.y, camera.halfWidth, camera.halfHeight) &&
               material.setVec4(light::eyePosition, exposure.viewpoint.x, exposure.viewpoint.y, eye.nearRadius, eye.peripheral) &&
               material.setVec4(light::eyeCone, eye.direction.x, eye.direction.y, eye.cutoff, eye.range) &&
               material.setVec4(light::lampBounds, lamp.position.x, lamp.position.y, lamp.inner, lamp.radius) &&
               material.setVec4(light::lampEnergy, lamp.r, lamp.g, lamp.b, lamp.intensity) &&
               material.setVec4(light::ambientLight, ambient.x, ambient.y, ambient.z, exposure.pulse) &&
               material.setVec4(light::shadowFilter, shadow.opacity, shadow.emitterRadius, inverseTexel, 0);
    }

  public:
    static bool configure(Material& material, float scatterPass) {
        return material.setFloat(light::scatterPass, scatterPass) &&
               material.setFloat(light::time, 0) && material.setVec4(light::view, 0, 0, 0, 0) &&
               material.setFloat(light::energyRange, LightFieldEncoding2D::energyRange) &&
               material.setFloat(light::glareThreshold, LightFieldEncoding2D::glareThreshold);
    }

    bool select(Material material, const auto& runtime) {
        Visibility2D empty;
        const LightExposure2D exposure{{}, nullptr, {}, {}, empty, {}, 1, {}};
        if (!uniforms(material, {}, exposure, 1) || !material.setVec4(light::lightGrid, 0, 0, 1, 1) ||
            !ShadowBlock2D::validate(material, runtime)) return false;
        light_ = std::move(material);
        return true;
    }
    bool update(const CameraProjection2D& camera, const LightExposure2D& exposure,
                unsigned cols, unsigned rows, Point2D shift) {
        const float texel = 2 * std::max(camera.halfWidth / cols, camera.halfHeight / rows);
        return uniforms(light_, camera, exposure, 1 / std::max(.001f, texel)) &&
               light_.setVec4(light::lightGrid, shift.x, shift.y, float(cols), float(rows));
    }
    bool draw(GameFrame& frame, DrawCommand command, float time) const {
        command.surface.material = frame.style(Material(light_));
        if (!frame.submit(command)) return false;
        auto scatter = light_;
        scatter.blend = "additive";
        if (!scatter.setFloat(light::scatterPass, 1) || !scatter.setFloat(light::time, time)) return false;
        command.surface.material = frame.style(std::move(scatter));
        return frame.submit(command);
    }
};
}
