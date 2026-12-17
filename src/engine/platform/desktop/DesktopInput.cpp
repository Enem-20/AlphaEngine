#include <Alpha/Engine/GameDevice.hpp>

namespace Alpha::Engine {
GameInput GameDevice::input(unsigned port) const {
    return runtime_ ? detail::desktopInput(windowService_, port) : GameInput{};
}
}
