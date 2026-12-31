#pragma once

#if defined(__ARM_NEON)
#include <Alpha/Contracts/Material.hpp>
#include <arm_neon.h>
#include <cstdint>

namespace Alpha::Engine::Android::filtered {
// Vector equivalents of the scalar 8-bit interpolation and rounded /255.
// Consume whole eight-pixel groups. The caller handles the clipped tail.
inline uint8x8_t interpolate(uint8x8_t a, uint8x8_t b, unsigned weight) {
    if (!weight) return a;
    if (weight == 256) return b;
    return vrshrn_n_u16(vmlal_u8(vmull_u8(a, vdup_n_u8(256-weight)), b, vdup_n_u8(weight)), 8);
}

inline uint8x8_t modulate(uint8x8_t a, uint8x8_t b) {
    auto n = vaddq_u16(vmull_u8(a, b), vdupq_n_u16(128));
    return vshrn_n_u16(vsraq_n_u16(n, n, 8), 8);
}

template<MaterialBlend Mode>
inline int composite(std::uint32_t* out, const std::uint32_t* top, const std::uint32_t* bottom,
                     unsigned weight, std::uint32_t tint, int x, int end) {
    const auto white = vdup_n_u8(255);
    for (; x + 8 <= end; x += 8) {
        auto* dst = reinterpret_cast<std::uint8_t*>(out + x);
        const auto a = vld4_u8(reinterpret_cast<const std::uint8_t*>(top + x));
        const auto b = vld4_u8(reinterpret_cast<const std::uint8_t*>(bottom + x));
        uint8x8_t alpha{};
        if constexpr (Mode != MaterialBlend::Multiply) {
            alpha = interpolate(a.val[3], b.val[3], weight);
            if (tint >> 24 != 255) alpha = modulate(alpha, vdup_n_u8(tint >> 24));
            if (!vget_lane_u64(vreinterpret_u64_u8(alpha), 0)) continue;
        }
        auto pixels = vld4_u8(dst);
        for (unsigned i = 0; i < 3; ++i) {
            auto source = interpolate(a.val[i], b.val[i], weight);
            auto& d = pixels.val[i];
            if constexpr (Mode == MaterialBlend::Multiply) d = modulate(d, source);
            else if constexpr (Mode == MaterialBlend::Additive) {
                source = modulate(source, vdup_n_u8(tint >> (i * 8)));
                d = vqadd_u8(d, modulate(source, alpha));
            } else {
                const auto t = vaddw_u8(vmovl_u8(alpha), vshr_n_u8(alpha, 7));
                const auto inverse = vsubq_u16(vdupq_n_u16(256), t);
                d = vrshrn_n_u16(vmlaq_u16(vmulq_u16(vmovl_u8(d), inverse), vmovl_u8(source), t), 8);
            }
        }
        pixels.val[3] = white;
        vst4_u8(dst, pixels);
    }
    return x;
}
}
#endif
