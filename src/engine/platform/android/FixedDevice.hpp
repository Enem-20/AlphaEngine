#pragma once
#include <Alpha/Engine/GameDevice.hpp>
#include "FixedRaster.hpp"
#include "Storage.hpp"

namespace Alpha::Engine::Android {
// One surface per active fixed runtime. The frame memory belongs to the caller.
struct Surface {
    std::uint32_t* pixels{};
    int width{}, height{}, stride{};
    GameInput pad{};
    FixedRaster raster{};
};
void attach(Surface* screen) noexcept;
}
