#pragma once

#include <bit>

namespace Alpha::Engine::detail {

// Keep the origin in [3.5,7) for the Q12 hardware projection. Scaling all
// three camera coordinates leaves x/z and y/z unchanged. The backend still
// checks every vertex and falls back to clipping if any point is out of range.
struct FarProjection {
    unsigned exponent{};

    explicit constexpr FarProjection(float depth) noexcept {
        const auto bits = std::bit_cast<unsigned>(depth);
        constexpr auto base = std::bit_cast<unsigned>(7.f);
        if (bits >= base && bits < std::bit_cast<unsigned>(4096.f))
            exponent = ((bits - base) & 0x7f800000u) + (1u << 23);
    }
    constexpr float scale(float value) const noexcept {
        auto bits = std::bit_cast<unsigned>(value);
        const unsigned e = bits & 0x7f800000u;
        if (e == 0x7f800000u) return value;
        if (e <= exponent) return value * std::bit_cast<float>((127u << 23) - exponent);
        return std::bit_cast<float>(bits - exponent);
    }
    constexpr float restore(float depth) const noexcept {
        // Only used for positive, normal depth sums emitted by the GTE.
        return std::bit_cast<float>(std::bit_cast<unsigned>(depth) + exponent);
    }
    constexpr void apply(auto& lens) const noexcept {
        if (!exponent) return;
        auto adjust = [&](auto& v) { v = {scale(v.x), scale(v.y), scale(v.z)}; };
        adjust(lens.scale);
        adjust(lens.p);
        lens.nearPlane = scale(lens.nearPlane);
        lens.farPlane = scale(lens.farPlane);
    }
};
} // namespace Alpha::Engine::detail
