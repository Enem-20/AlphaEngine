#ifndef ALPHA_FORWARD_PLUS_TILES_HPP
#define ALPHA_FORWARD_PLUS_TILES_HPP

#define ALPHA_LIGHT_TILE 16u
#define ALPHA_LIGHT_GROUP 8

#ifdef __cplusplus
#include <cstdint>

namespace Alpha::Engine::Render::vulkan {

// Each 32-light block covers all tiles, in row-major order. No fixed
// per-tile light budget, atomic counters or list overflow.
struct LightTiles {
    static constexpr unsigned tileSize = ALPHA_LIGHT_TILE, groupSize = ALPHA_LIGHT_GROUP;
    unsigned columns{}, rows{}, blocks{};
    constexpr LightTiles(unsigned width, unsigned height, unsigned capacity) noexcept
        : columns(width / tileSize + (width % tileSize != 0)),
          rows(height / tileSize + (height % tileSize != 0)),
          blocks(capacity / 32 + (capacity % 32 != 0)) {}
    constexpr std::uint64_t count() const noexcept { return std::uint64_t(columns) * rows; }
    constexpr std::uint64_t maskBytes() const noexcept { return count() * blocks * sizeof(std::uint32_t); }
};

}
#undef ALPHA_LIGHT_TILE
#undef ALPHA_LIGHT_GROUP
#else
uvec2 alphaLightTiles(uvec2 extent) {
    return (extent + ALPHA_LIGHT_TILE - 1u) / ALPHA_LIGHT_TILE;
}

// Shared by the compute producer and fragment consumers.
uint alphaLightWord(uvec2 tile, uvec2 tiles, uint block) {
    return (block * tiles.y + tile.y) * tiles.x + tile.x;
}

// Call while mask != 0u. Light indices retain their input order.
uint alphaPopLight(inout uint mask, uint block) {
    uint index = block * 32u + uint(findLSB(mask));
    mask &= mask - 1u;
    return index;
}
#endif
#endif
