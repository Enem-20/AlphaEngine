#include <Alpha/Engine/GameDevice.hpp>
#include <SDL3/SDL_keyboard.h>
#include <string>

namespace Alpha::Engine {
Key keyFromName(std::string_view name) noexcept {
    const std::string text(name);
    return static_cast<Key>(SDL_GetScancodeFromName(text.c_str()));
}

GameInput GameDevice::input(unsigned port) const {
    return runtime_ ? detail::desktopInput(windowService_, port) : GameInput{};
}
}
