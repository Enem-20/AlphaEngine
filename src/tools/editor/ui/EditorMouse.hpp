#pragma once

#include <Alpha/Contracts/Window.hpp>
#include <algorithm>
#include <string>
#include <vector>

namespace Editor {
enum MouseButtonMask : std::uint8_t {
    LeftButton = 1u << 0,
    MiddleButton = 1u << 1,
    RightButton = 1u << 2
};

struct MouseFrame {
    float wheel{}, wheelX{}, wheelY{}, pressX{}, pressY{}, relativeX{}, relativeY{};
    int rows{}, columns{};
    float horizontal{};
    bool shift{}, control{};
    std::uint8_t pressed{}, held{};
    bool twice{}, thrice{}, alt{};
    struct Drop { std::string path; float x, y; };
    std::vector<Drop> files;
};

class EditorMouse {
    float fraction_{}, horizontalFraction_{};

  public:
    MouseFrame read(const Alpha::Engine::Window* window, int width, int height) {
        if (!window) return {};
        auto input = window->input();
        if (!input) return {};

        MouseFrame result;
        result.held = input->buttons;
        result.alt = window->isKeyDown(Alpha::Engine::Key::LeftAlt) ||
                     window->isKeyDown(Alpha::Engine::Key::RightAlt);
        result.shift = window->isKeyDown(Alpha::Engine::Key::LeftShift) ||
                       window->isKeyDown(Alpha::Engine::Key::RightShift);
        result.control = window->isKeyDown(Alpha::Engine::Key::LeftCtrl) ||
                         window->isKeyDown(Alpha::Engine::Key::RightCtrl) ||
                         window->isKeyDown(Alpha::Engine::Key::LeftSuper) ||
                         window->isKeyDown(Alpha::Engine::Key::RightSuper);
        const float windowWidth = static_cast<float>(window->width().value_or(width));
        const float windowHeight = static_cast<float>(window->height().value_or(height));
        const float scaleX = windowWidth > 0 ? static_cast<float>(width) / windowWidth : 1.f;
        const float scaleY = windowHeight > 0 ? static_cast<float>(height) / windowHeight : 1.f;

        for (const auto& event : input->events) {
            using Alpha::Engine::InputEventType;
            switch (event.type) {
            case InputEventType::MouseDown: {
                const auto button = static_cast<unsigned>(event.button);
                if (!button || button > 3) break;
                result.pressed |= static_cast<std::uint8_t>(1u << (button - 1));
                result.pressX = event.x * scaleX;
                result.pressY = event.y * scaleY;
                if (event.button == Alpha::Engine::MouseButton::Left) {
                    result.twice = event.clicks >= 2;
                    result.thrice = event.clicks >= 3;
                }
                break;
            }
            case InputEventType::MouseWheel:
                result.wheel += event.wheelY;
                result.horizontal += event.wheelX;
                result.wheelX = event.x * scaleX;
                result.wheelY = event.y * scaleY;
                result.shift = Alpha::Engine::hasModifier(event.modifiers, Alpha::Engine::KeyModifier::Shift);
                break;
            case InputEventType::MouseMotion:
                result.relativeX += event.deltaX * scaleX;
                result.relativeY += event.deltaY * scaleY;
                break;
            case InputEventType::FileDrop:
                result.files.push_back({event.text, event.x * scaleX, event.y * scaleY});
                break;
            default:
                break;
            }
        }

        result.wheel = std::clamp(result.wheel, -20.f, 20.f);
        const auto sideways = result.horizontal ? result.horizontal : result.shift ? -result.wheel : 0.f;
        horizontalFraction_ += std::clamp(sideways, -20.f, 20.f) * 5;
        result.columns = static_cast<int>(horizontalFraction_);
        horizontalFraction_ -= result.columns;
        fraction_ -= result.wheel * 3;
        result.rows = static_cast<int>(fraction_);
        fraction_ -= result.rows;
        return result;
    }
};
}
