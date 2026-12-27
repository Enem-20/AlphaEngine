#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Result.hpp>

namespace Alpha::Engine::detail {
class GlowTexture {
    mutable unsigned row_{};

public:
    static constexpr unsigned width = 64, height = 64, entries = 32, revision = 1;

    static Status readPixels(std::uint16_t* out, unsigned count) {
        if (count != entries) return fail("Invalid glow palette size");
        for (unsigned i = 0; i < entries; ++i) out[i] = pixel(i * 0x080808);
        return {};
    }

    bool readIndices(std::uint8_t* out, unsigned count) const noexcept {
        if (count != width || row_ >= height) return false;
        const int y = int(row_++) - 32;
        for (int x = -32; x < 32; ++x) {
            const int t = 1024 - x * x - y * y;
            *out++ = t > 0 ? (t * t * 255) >> 23 : 0;
        }
        return true;
    }
};
}
