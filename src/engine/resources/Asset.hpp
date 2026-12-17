#pragma once

#include <Alpha/Contracts/Asset.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/SceneMaterialTypes.hpp>
#endif

namespace Alpha::Engine {
template<AssetType T>
struct AssetRef {
#if ALPHA_PS1
    packed::Text<96> path;
#else
    std::string path;
#endif

    [[nodiscard]] Result<Asset<T>> load(const auto& reader) const {
        return reader.template load<T>(path);
    }
};

}

#if !ALPHA_PACKED_GAME && !ALPHA_PS1
#include <Alpha/Engine/detail/AssetReflection.hpp>
#endif
