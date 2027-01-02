#ifndef ALPHA_VISIBILITY_GRID_HPP
#define ALPHA_VISIBILITY_GRID_HPP

// Shared by the conservative CPU rasterizer and the GPU visibility test.
// Coordinates cover [-2,2] x [-1,1] before applying the window aspect ratio.
#define ALPHA_DEPTH_WIDTH 64
#define ALPHA_DEPTH_HEIGHT 32
#define ALPHA_DEPTH_INSET 0.03125
#define ALPHA_DEPTH_NEAR 0.05

#ifdef __cplusplus
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace Alpha::Engine::Render {

struct VisibilityGrid {
    static constexpr unsigned width = ALPHA_DEPTH_WIDTH, height = ALPHA_DEPTH_HEIGHT;
    static constexpr double inset = ALPHA_DEPTH_INSET, nearPlane = ALPHA_DEPTH_NEAR;
    std::uint32_t pass{};
    unsigned mask{};
    std::array<float, width * height> depth{};

    bool matches(std::uint32_t scenePass, unsigned visibility) const noexcept {
        return pass == scenePass && mask == visibility;
    }
};

// Inverse depth is positive only for fully covered cells. Taking the minimum
// ensures that even a single uncovered cell prevents a coarse rejection.
struct DepthPyramid {
    static constexpr unsigned width = VisibilityGrid::width, height = VisibilityGrid::height;
    static_assert(std::has_single_bit(height) && width == 2 * height);
    static constexpr unsigned levels = std::bit_width(height); // Last level is 2 x 1.
    static constexpr unsigned offset(unsigned level) noexcept {
        return (width * height - ((width * height) >> (2 * level))) * 4 / 3;
    }
    std::array<float, width * height * 4 / 3> cells;

    explicit DepthPyramid(const VisibilityGrid& grid) noexcept {
        std::copy(grid.depth.begin(), grid.depth.end(), cells.begin());
        for (unsigned level = 1; level < levels; ++level) {
            const unsigned stride = width >> (level - 1);
            const float* source = cells.data() + offset(level - 1);
            float* out = cells.data() + offset(level);
            for (unsigned y = 0; y < (height >> level); ++y, source += 2 * stride) {
                const float* next = source + stride;
                for (unsigned x = 0; x < stride; x += 2)
                    *out++ = std::min(std::min(source[x], source[x+1]), std::min(next[x], next[x+1]));
            }
        }
    }
};

static_assert(DepthPyramid::offset(DepthPyramid::levels - 1) + 2 == sizeof(DepthPyramid) / sizeof(float));
}
#undef ALPHA_DEPTH_WIDTH
#undef ALPHA_DEPTH_HEIGHT
#undef ALPHA_DEPTH_INSET
#undef ALPHA_DEPTH_NEAR
#endif
#endif
