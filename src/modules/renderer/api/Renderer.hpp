#pragma once

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/Material.hpp>
#include <SDL3/SDL_scancode.h>
#include <string_view>

using Compare = Alpha::Engine::Compare;
using StencilOp = Alpha::Engine::StencilOp;
using CullMode = Alpha::Engine::CullMode;

enum class Key {
    A = SDL_SCANCODE_A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit1 = SDL_SCANCODE_1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, Digit0,
    Enter = SDL_SCANCODE_RETURN, Escape, Backspace, Tab, Space,
    Minus = SDL_SCANCODE_MINUS, Equals, LeftBracket, RightBracket, Backslash,
    Semicolon = SDL_SCANCODE_SEMICOLON, Apostrophe, Grave, Comma, Period, Slash, CapsLock,
    F1 = SDL_SCANCODE_F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    PrintScreen = SDL_SCANCODE_PRINTSCREEN, ScrollLock, Pause,
    Insert = SDL_SCANCODE_INSERT, Home, PageUp, Delete, End, PageDown,
    Right = SDL_SCANCODE_RIGHT, Left, Down, Up,
    NumLock = SDL_SCANCODE_NUMLOCKCLEAR, NumpadDivide, NumpadMultiply, NumpadMinus, NumpadPlus, NumpadEnter,
    Numpad1 = SDL_SCANCODE_KP_1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
    Numpad0, NumpadPeriod,
    LeftCtrl = SDL_SCANCODE_LCTRL, LeftShift, LeftAlt, LeftSuper, RightCtrl, RightShift, RightAlt, RightSuper
};

namespace Input {
bool isKeyPressed(const Alpha::Engine::NativeContext& context, Key key) noexcept;
bool isKeyDown(const Alpha::Engine::NativeContext& context, Key key) noexcept;
}

namespace Renderer {
std::string_view backend(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t presentedFrames(const Alpha::Engine::NativeContext& context) noexcept;
std::uint32_t activeMsaaSamples(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t maxMaterialBytes(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t maxMaterialTextures(const Alpha::Engine::NativeContext& context) noexcept;
}
