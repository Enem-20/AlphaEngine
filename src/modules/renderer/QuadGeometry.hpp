#pragma once

#include <array>
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#  include <emmintrin.h>
#endif

namespace Alpha::Engine::Render {

inline std::array<float, 8> quadCorners(float x, float y, float w, float h,
                                         float c, float s) noexcept {
#if !defined(ALPHA_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
    const auto center = _mm_setr_ps(x, y, x, y);
    const auto rotation = _mm_setr_ps(c, s, c, s);
    const auto perpendicular = _mm_shuffle_ps(rotation, rotation, _MM_SHUFFLE(0, 1, 0, 1));
    const auto across = _mm_mul_ps(rotation, _mm_setr_ps(-w, -w, w, w));
    const auto down = _mm_mul_ps(perpendicular, _mm_setr_ps(h, -h, h, -h));
    const auto row = _mm_add_ps(center, across);
    const auto reversed = _mm_shuffle_ps(row, row, _MM_SHUFFLE(1, 0, 3, 2));
    std::array<float, 8> xy;
    _mm_storeu_ps(xy.data(), _mm_add_ps(row, down));
    _mm_storeu_ps(xy.data() + 4, _mm_sub_ps(reversed, down));
    return xy;
#else
    return {x - c*w + s*h, y - s*w - c*h, x + c*w + s*h, y + s*w - c*h,
            x + c*w - s*h, y + s*w + c*h, x - c*w - s*h, y - s*w + c*h};
#endif
}

}
