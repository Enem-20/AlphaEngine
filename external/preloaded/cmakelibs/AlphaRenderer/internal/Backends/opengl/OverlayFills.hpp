#pragma once

#include "../SpriteBatch.hpp"
#include <cstring>
#include <optional>

namespace Alpha::Engine::Render::GL {

// A plain tinted UI rectangle can use an opaque white texel from the
// neighbouring atlas. The existing draw list can then batch backgrounds
// and labels without reordering transparent elements.
class OverlayFills {
    using UV = std::array<float, 4>;
    std::uint64_t version_{};
    std::optional<UV> white_;

    static std::optional<UV> whiteTexel(const Texture& image) {
        const std::size_t w = image.width, h = image.height;
        if (w < 3 || h < 3 || image.pixels.size() / 4 / w < h) return {};
        // Keep a one-texel margin for bilinear filtering and rounding.
        // Bound the cold search even for very large or animated atlases.
        constexpr std::size_t searchLimit = 32768;
        constexpr std::uint32_t row[]{UINT32_MAX, UINT32_MAX, UINT32_MAX};
        const auto limit = std::min(searchLimit, w * (h - 2) - 2);
        for (std::size_t i = 0; i < limit; ++i) {
            const auto* p = image.pixels.data() + 4 * i;
            if (std::memcmp(p, row, sizeof(row)) || i % w + 2 >= w) continue;
            if (std::memcmp(p + 4 * w, row, sizeof(row)) ||
                std::memcmp(p + 8 * w, row, sizeof(row))) continue;
            return UV{(i % w + 1.5f) / w, (i / w + 1.5f) / h, 0, 0};
        }
        return {};
    }

public:
    void batch(std::span<Quad> sorted) {
        // Only bridge gaps between runs of the same atlas. Inspect at most
        // one atlas per frame and never retain pointers into the snapshot.
        const Asset<Texture>* atlas{};
        auto end = sorted.size();
        while (end && sorted[end - 1].overlayWindow) {
            const auto& right = sorted[--end];
            if (!right.texture || right.shader || right.mesh || right.renderTexture != UINT32_MAX) continue;
            const auto last = end;
            while (end && !sorted[end - 1].texture &&
                   compatibleSprites(sorted[end - 1], right, nullptr, nullptr)) --end;
            if (!end || end == last) continue;
            const auto& left = sorted[end - 1];
            if (left.filter != right.filter || !compatibleSprites(left, right, left.texture, right.texture)) continue;
            if (!atlas) {
                atlas = right.texture;
                if (!*atlas || !atlas->version()) return;
                if (version_ != atlas->version()) {
                    white_ = whiteTexel(**atlas);
                    version_ = atlas->version();
                }
                if (!white_) return;
            }
            if (right.texture != atlas) continue;
            for (auto& item : sorted.subspan(end, last - end)) {
                item.texture = atlas;
                item.filter = right.filter;
                item.uv = *white_;
            }
        }
    }
};

}
