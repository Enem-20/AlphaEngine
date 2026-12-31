#pragma once

#include "Storage.hpp"
#include <Alpha/Engine/GameDevice.hpp>

namespace Alpha::Engine::Android {
// Borrowed by the device on the activity thread. pixels is valid only during a frame.
struct Surface {
    std::uint32_t* pixels{};
    int width{}, height{}, stride{};
    GameInput pad{};
    PointerState pointer{};
};
void attach(Surface* screen) noexcept;
}
