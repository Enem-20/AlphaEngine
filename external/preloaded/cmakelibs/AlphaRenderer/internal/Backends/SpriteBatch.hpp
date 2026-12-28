#pragma once

#include "RenderTypes.hpp"
#include <cstring>
#include <type_traits>

namespace Alpha::Engine::Render {

inline constexpr std::size_t spriteBatchSize = 8192;

struct SpriteInstance {
    std::array<float, 8> xy;
    std::array<float, 4> color, uv;

    explicit SpriteInstance(const Quad& quad) : xy(quad.xy), color(quad.color), uv(quad.uv) {
        if (!quad.triangle) return;
        const auto a = quad.texCoord(0), b = quad.texCoord(1), c = quad.texCoord(2);
        uv = {a[0], a[1], b[0], b[1]};
        xy[6] = c[0];
        xy[7] = c[1];
    }
};
static_assert(sizeof(SpriteInstance) == 64);

inline bool sameRasterState(const RasterState& a, const RasterState& b) {
    if constexpr (std::has_unique_object_representations_v<RasterState>)
        return std::memcmp(&a, &b, sizeof(RasterState)) == 0;
    return a == b;
}

template<class Image>
inline bool compatibleSprites(const Quad& a, const Quad& b, Image first, Image second, auto sameShader) {
    if (first != second || a.mesh || b.mesh || a.triangle != b.triangle || a.blend != b.blend ||
        a.pass != b.pass || a.renderTexture != b.renderTexture || a.overlayWindow != b.overlayWindow || !sameRasterState(a.state, b.state)) return false;
    if (!a.shader || !b.shader) return a.shader == b.shader;
    return sameShader(*a.shader, *b.shader);
}

template<class Image>
inline bool compatibleSprites(const Quad& a, const Quad& b, Image first, Image second) {
    return compatibleSprites(a, b, first, second, [](const ShaderDraw&, const ShaderDraw&) { return false; });
}
}
