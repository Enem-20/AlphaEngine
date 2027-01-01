#pragma once

#include <cstddef>
#include <cstdint>
#if __has_include(<compare>)
#include <compare>
#endif

namespace Alpha::Engine {

struct Texture;
struct Model;
struct Material;

template<class T>
concept AssetType = requires { static_cast<const char*>(T::assetType); };

// Identifies one immutable revision in its resource service. A handle does
// not pin the resource. Keep the Asset alive until consumers have finished.
// GPU descriptor slots are backend-local and may change between frames.
template<class T>
class ResourceHandle {
public:
#if ALPHA_MEGADRIVE
    // Immutable cartridge data uses one-based indices into ROM/VDP tables.
    using Value = unsigned;
#elif ALPHA_PS1
    using Value = unsigned long long;
#else
    using Value = std::uint64_t;
#endif
    constexpr ResourceHandle() noexcept = default;
    explicit constexpr ResourceHandle(Value revision) noexcept : revision_(revision) {}

    [[nodiscard]] constexpr Value value() const noexcept { return revision_; }
    constexpr explicit operator bool() const noexcept { return revision_ != 0; }
    constexpr bool operator==(const ResourceHandle&) const noexcept = default;
#if __has_include(<compare>)
    constexpr auto operator<=>(const ResourceHandle&) const noexcept = default;
#else
    constexpr bool operator<(ResourceHandle rhs) const noexcept { return revision_ < rhs.revision_; }
#endif

private:
    Value revision_{};
};

using TextureHandle = ResourceHandle<Texture>;
using MeshHandle = ResourceHandle<Model>;
using MaterialHandle = ResourceHandle<Material>;

struct ResourceHandleHash {
    template<class T>
    constexpr std::size_t operator()(ResourceHandle<T> handle) const noexcept {
        if constexpr (sizeof(std::size_t) < sizeof(handle.value()))
            return static_cast<std::size_t>(handle.value() ^ (handle.value() >> 32));
        return static_cast<std::size_t>(handle.value());
    }
};

}
