#pragma once

#include <Alpha/Engine/detail/LightExposure2D.hpp>

namespace Alpha::Engine::detail {
class LightTexture2D {
    std::uint64_t encoded_{};

    static void encode(const StaticLightGrid2D& grid, std::uint8_t* out) {
        auto byte = [](float value) { return std::uint8_t(std::clamp(value * 255 + .5f, 0.f, 255.f)); };
        auto energy = [&](float v) { return byte(std::sqrt(std::max(0.f, v) / LightFieldEncoding2D::energyRange)); };
        for (const auto& sample : grid.cells()) {
            *out++ = energy(sample.light.x);
            *out++ = energy(sample.light.y);
            *out++ = energy(sample.light.z);
            *out++ = byte(sample.scatter * light::scatterScale);
        }
    }

  public:
    void invalidate() { encoded_ = 0; }
    void update(const StaticLightGrid2D& grid, auto& overlay) {
        if (encoded_ && encoded_ == grid.contentRevision()) return;
        encode(grid, overlay.begin(grid.width(), grid.height()));
        encoded_ = grid.contentRevision();
    }
};
}
