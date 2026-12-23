#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <array>
#include <cmath>

namespace Alpha::Engine::detail {
struct MaterialImages {
    Asset<Material> base;
    Asset<Texture> texture;
};

inline Result<MaterialImages> resolveMaterialImages(const auto& resources, const std::string& source,
                                                     const std::string& texture) {
    MaterialImages images;
    if (!source.empty()) {
        auto asset = resources.template load<Material>(source);
        if (!asset) return fail("Material " + source + ": " + asset.error());
        images.base = std::move(*asset);
    }
    const auto& path = texture.empty() && images.base ? images.base->texture : texture;
    if (!path.empty()) {
        auto asset = resources.template load<Texture>(path);
        if (!asset) return fail("Material " + path + ": " + asset.error());
        images.texture = std::move(*asset);
    }
    return images;
}

inline bool validMaterialTint(float tint) { return tint >= 0 && tint <= 1; }

inline Status composeMaterialUV(std::array<float, 4>& uv, const Material& material) {
    uv = {material.offsetU + uv[0] * material.scaleU, material.offsetV + uv[1] * material.scaleV,
          material.scaleU * uv[2], material.scaleV * uv[3]};
    if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]) ||
        !std::isfinite(uv[0] + uv[2]) || !std::isfinite(uv[1] + uv[3]))
        return fail("Non-finite material UV");
    return {};
}
}
