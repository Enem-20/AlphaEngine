#pragma once

#include <Alpha/Engine/detail/StaticLightGrid2D.hpp>

namespace Alpha::Engine::detail {
struct LightFieldEncoding2D {
    static constexpr float energyRange = 4.f;
    static constexpr float glareThreshold = .98f;
    static constexpr auto encodedGlare =
        std::uint8_t(glareThreshold * glareThreshold / energyRange * 255.f);
};

struct LightExposure2D {
    Point2D viewpoint;
    const Visibility2D* obstruction;
    const ViewLight2D& eye;
    const LightSource2D& lantern;
    const Visibility2D& shadows;
    Vec3 ambient;
    float pulse;
    PointShadow2D lanternShadow;

    template<bool Shader>
    void shade(const Irradiance2D& sample, Point2D point, float edge, float texel, std::uint8_t* out) const {
        auto d = point - viewpoint;
        float len = d.length();
        float proximityWeight = eye.proximity(len);
        const float visible = obstruction ? eye.exposure(*obstruction, d, len, proximityWeight) :
                                            eye.directionalExposure(d, len, proximityWeight);
        float spot = lantern.sample(point, {});
        if (spot > 0)
            spot *= std::lerp(1 - lanternShadow.opacity, 1.f,
                              shadows.transmission(point - lantern.position, lanternShadow.emitterRadius, texel));
        const float bounce = .58f * proximityWeight * (1 - visible);
        float dim = (1 - visible - bounce) * std::clamp(eye.peripheral, 0.f, 1.f);
        float lit = visible * (1 + .10f * proximityWeight) + bounce;
        auto channel = [&](float base, float background, float lamp, float gain) {
            const float energy = std::max(0.f, (base + background) * pulse + spot * lamp);
            const float weight = gain * edge;
            if constexpr (Shader) return energy * weight * weight / LightFieldEncoding2D::energyRange;
            else return std::sqrt(energy) * weight;
        };
        auto byte = [](float v) { return std::uint8_t(std::clamp(v * 255.f, 0.f, 255.f)); };
        float red = channel(sample.light.x, ambient.x, lantern.r, .86f * dim + 1.03f * lit);
        float green = channel(sample.light.y, ambient.y, lantern.g, 1.02f * dim + .98f * lit);
        float blue = channel(sample.light.z, ambient.z, lantern.b, 1.16f * dim + .91f * lit);
        float glow = sample.scatter * (light::scatterScale - light::scatterAttenuation * visible);
        if constexpr (!Shader) glow += std::max(0.f, red - LightFieldEncoding2D::glareThreshold) * .12f;
        out[0] = byte(red);
        out[1] = byte(green);
        out[2] = byte(blue);
        out[3] = byte(glow);
    }
};

}
