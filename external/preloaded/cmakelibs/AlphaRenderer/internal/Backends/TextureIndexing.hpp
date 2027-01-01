#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render::TextureIndexing {

inline bool eligible(const Quad& q) noexcept {
    return !q.shader && (!q.mesh || q.world()) && q.renderTexture == UINT32_MAX;
}

// An attachment replacing albedo for the whole pass uses the classic layout.
inline bool overridesAlbedo(const FrameStyle* style) {
    return style && style->graph && std::ranges::any_of(style->graph->nodes, [](const GraphNode& node) {
        return (node.kind == GraphKind::Scene || node.kind == GraphKind::Depth) &&
               !node.selectiveTextures && !node.inputs.empty();
    });
}

inline bool different(const Quad& first, const Quad& next) {
    return first.filter != next.filter || (first.texture != next.texture &&
        (!first.texture || !next.texture || first.texture->handle() != next.texture->handle()));
}

// Keep compact instances and command reuse for long runs of one texture.
// Bound the probe on large frames. A missed transition only costs a draw.
inline bool mixed(std::span<const Quad> quads) {
    if (quads.size() > 128) {
        constexpr std::size_t probes = 8, adjacent = 4;
        unsigned transitions = 0;
        for (std::size_t i = 0; i < probes; ++i) {
            const auto base = (quads.size() - adjacent - 1) / (probes - 1) * i;
            for (std::size_t j = base; j < base + adjacent; ++j)
                if (eligible(quads[j]) && eligible(quads[j + 1]) && different(quads[j], quads[j + 1]) &&
                    ++transitions >= 3) return true;
        }
        return false;
    }
    const Quad* first = nullptr;
    for (const auto& q : quads) {
        if (!eligible(q)) continue;
        if (!first) first = &q;
        else if (different(*first, q)) return true;
    }
    return false;
}

}
