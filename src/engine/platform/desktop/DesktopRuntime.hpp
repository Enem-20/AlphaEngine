#pragma once

#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/Runtime.hpp>

namespace Alpha::Engine {
struct GameDevice::Desktop {
    detail::DesktopHost engine;
};
}
