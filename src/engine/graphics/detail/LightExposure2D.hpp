#pragma once

#include <Alpha/Engine/detail/StaticLightGrid2D.hpp>

#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#include <emmintrin.h>
#include <cstring>
#endif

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
        shade(Shader, sample, point, edge, texel, out);
    }

    void shade(bool shader, const Irradiance2D& sample, Point2D point, float edge, float texel, std::uint8_t* out) const {
        auto d = point - viewpoint;
        float len = d.length();
        float proximityWeight = eye.proximity(len);
        const float visible = obstruction ? eye.exposure(*obstruction, d, len, proximityWeight) :
                                            eye.directionalExposure(d, len, proximityWeight);
        float spot = lantern.sampleUnobstructed(point);
        if (spot > 0)
            spot *= std::lerp(1 - lanternShadow.opacity, 1.f,
                              shadows.transmission(point - lantern.position, lanternShadow.emitterRadius, texel));
        const float bounce = .58f * proximityWeight * (1 - visible);
        const float dim = (1 - visible - bounce) * std::clamp(eye.peripheral, 0.f, 1.f);
        const float lit = visible * (1 + .10f * proximityWeight) + bounce;
        const float glow = sample.scatter * (light::scatterScale - light::scatterAttenuation * visible);
        encode(shader, sample.light, spot, dim, lit, edge, glow, out);
    }

    static constexpr Vec3 dimGain{.86f, 1.02f, 1.16f}, litGain{1.03f, .98f, .91f};

    void encode(bool shader, Vec3 base, float spot, float dim, float lit, float edge, float glow, std::uint8_t* out) const {
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
        // Compute the three color channels together, preserving the scalar order of
        // operations and truncation. The fourth lane receives scatter before packing.
        auto rgb = [](Vec3 c) { return _mm_setr_ps(c.x, c.y, c.z, 0); };
        const auto gain = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(dim), rgb(dimGain)),
                                     _mm_mul_ps(_mm_set1_ps(lit), rgb(litGain)));
        const auto weight = _mm_mul_ps(gain, _mm_set1_ps(edge));
        const auto lamp = _mm_setr_ps(lantern.r, lantern.g, lantern.b, 0);
        const auto background = _mm_mul_ps(_mm_add_ps(rgb(base), rgb(ambient)), _mm_set1_ps(pulse));
        const auto energy = _mm_max_ps(_mm_setzero_ps(), _mm_add_ps(background, _mm_mul_ps(lamp, _mm_set1_ps(spot))));
        __m128 color;
        if (shader)
            color = _mm_mul_ps(_mm_mul_ps(_mm_mul_ps(energy, weight), weight),
                               _mm_set1_ps(1.f / LightFieldEncoding2D::energyRange));
        else {
            color = _mm_mul_ps(_mm_sqrt_ps(energy), weight);
            glow += std::max(0.f, _mm_cvtss_f32(color) - LightFieldEncoding2D::glareThreshold) * .12f;
        }
        color = _mm_add_ps(color, _mm_setr_ps(0, 0, 0, glow));
        const auto scale = _mm_set1_ps(255.f);
        const auto scaled = _mm_max_ps(_mm_setzero_ps(), _mm_min_ps(scale, _mm_mul_ps(color, scale)));
        const auto values = _mm_cvttps_epi32(scaled);
        const auto words = _mm_packs_epi32(values, values);
        const auto bytes = _mm_cvtsi128_si32(_mm_packus_epi16(words, words));
        std::memcpy(out, &bytes, sizeof(bytes));
#else
        encodeScalar(shader, base, spot, dim, lit, edge, glow, out);
#endif
    }

    void encodeScalar(bool shader, Vec3 base, float spot, float dim, float lit, float edge, float glow,
                      std::uint8_t* out) const {
        auto channel = [&](float value, float background, float lamp, float gain) {
            const float energy = std::max(0.f, (value + background) * pulse + spot * lamp);
            const float weight = gain * edge;
            if (shader) return energy * weight * weight / LightFieldEncoding2D::energyRange;
            else return std::sqrt(energy) * weight;
        };
        auto byte = [](float v) { return std::uint8_t(std::clamp(v * 255.f, 0.f, 255.f)); };
        float red = channel(base.x, ambient.x, lantern.r, dimGain.x * dim + litGain.x * lit);
        float green = channel(base.y, ambient.y, lantern.g, dimGain.y * dim + litGain.y * lit);
        float blue = channel(base.z, ambient.z, lantern.b, dimGain.z * dim + litGain.z * lit);
        if (!shader) glow += std::max(0.f, red - LightFieldEncoding2D::glareThreshold) * .12f;
        out[0] = byte(red);
        out[1] = byte(green);
        out[2] = byte(blue);
        out[3] = byte(glow);
    }
};

}
