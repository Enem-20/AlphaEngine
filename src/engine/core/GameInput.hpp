#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Contracts/Window.hpp>
#endif

namespace Alpha::Engine {

enum class GameButton : unsigned short {
    Select = 1, Start = 8, Up = 16, Right = 32, Down = 64, Left = 128,
    L2 = 256, R2 = 512, L1 = 1024, R1 = 2048,
    Triangle = 4096, Circle = 8192, Cross = 16384, Square = 32768
};

struct PointerInput {
    float x{}, y{};
    bool hover{}, click{};
};

struct GameInput {
    unsigned short buttons{}, pressed{};
    bool held(GameButton key) const { return (buttons & static_cast<unsigned short>(key)) != 0; }
    bool down(GameButton key) const { return (pressed & static_cast<unsigned short>(key)) != 0; }
};

namespace detail {
struct GamepadBinding {
    GameButton button;
    unsigned char scancodes[2];
};

inline constexpr GamepadBinding gamepadKeys[]{
    {GameButton::Up,       {82, 26}},
    {GameButton::Down,     {81, 22}},
    {GameButton::Left,     {80,  4}},
    {GameButton::Right,    {79,  7}},
    {GameButton::Cross,    {44,  9}},
    {GameButton::Start,    {40, 10}},
    {GameButton::Square,   {62, 30}},
    {GameButton::Triangle, {66, 31}},
    {GameButton::Select,   {43,  0}}
};

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
[[nodiscard]] inline GameInput desktopInput(Windows windows, unsigned port) noexcept {
    if (port > 1) return {};
    auto window = windows.main();
    if (!window) return {};
    GameInput result;
    for (const auto& binding : gamepadKeys) {
        const auto code = binding.scancodes[port];
        if (!code) continue;
        const auto mask = static_cast<unsigned short>(binding.button);
        if (window->isKeyDown(code)) result.buttons |= mask;
        if (window->isKeyPressed(code)) result.pressed |= mask;
    }
    return result;
}
#endif
}

}
