#pragma once

#include <Alpha/Contracts/ResourceHandle.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/SceneMaterialTypes.hpp>
#include <type_traits>
#else
#include <string>
#endif

namespace Alpha::Engine {

struct ShaderSource;
template<class T> struct AssetRefView;

// Persistent, typed asset paths for authoring, scene storage and loading.
// Keep existing fixed-layout mesh paths and the material codec's path limit.
template<class T>
struct AssetRef {
#if ALPHA_PS1
    using Path = packed::Text<std::is_same_v<T, Material> || std::is_same_v<T, Texture> ||
                              std::is_same_v<T, ShaderSource> ? 100 : 96>;
#else
    using Path = std::string;
#endif
    Path path;

    [[nodiscard]] AssetRefView<T> view() const & noexcept { return {path}; }
    AssetRefView<T> view() const && = delete;
    [[nodiscard]] auto load(const auto& reader) const requires AssetType<T> {
        return view().load(reader);
    }
};

using TextureRef = AssetRef<Texture>;
using MeshRef = AssetRef<Model>;
using MaterialRef = AssetRef<Material>;
using ShaderRef = AssetRef<ShaderSource>;

// Borrow paths in frame loops without copying strings or console buffers.
template<class T>
struct AssetRefView {
    const typename AssetRef<T>::Path& path;

    [[nodiscard]] auto load(const auto& reader) const requires AssetType<T> {
        return reader.template load<T>(path);
    }
};

}
