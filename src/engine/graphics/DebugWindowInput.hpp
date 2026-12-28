#pragma once

#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>

namespace Alpha::Engine::detail {
class DebugWindowInput {
    Authoring::DebugStream stream_;
    bool positioned_{};

    static bool inside(float x, float y, int width, int height) {
        return x >= 0 && x < width && y >= 0 && y < height;
    }
    static bool key(WindowInput& input, const InputEvent& event) {
        const auto code = static_cast<unsigned>(event.key);
        if (!code || code >= WindowInput::keyCount) return false;
        const bool down = event.type == InputEventType::KeyDown;
        if (down && event.repeat && !input.down[code]) return false;
        if (down && !event.repeat && !input.down[code]) input.pressed[code] = true;
        input.down[code] = down;
        return true;
    }
    static bool mouse(WindowInput& input, PointerState& pointer, const InputEvent& event) {
        const bool click = event.type == InputEventType::MouseDown || event.type == InputEventType::MouseUp;
        if (click && (event.button < MouseButton::Left || event.button > MouseButton::Right)) return false;
        if (!std::isfinite(event.x) || !std::isfinite(event.y)) return false;
        pointer.x = event.x;
        pointer.y = event.y;
        pointer.inside = inside(event.x, event.y, pointer.drawableWidth, pointer.drawableHeight);
        if (!click) return true;
        const auto bit = 1u << (unsigned(event.button) - 1);
        const bool down = event.type == InputEventType::MouseDown;
        if (bool(input.buttons & bit) == down) return false;
        input.buttons ^= bit;
        if (event.button == MouseButton::Left) {
            pointer.down = down;
            pointer.hasEdgePositions = true;
            if (down) {
                pointer.pressed = true;
                pointer.pressX = event.x;
                pointer.pressY = event.y;
                pointer.pressInside = pointer.inside;
            } else {
                pointer.released = true;
                pointer.releaseX = event.x;
                pointer.releaseY = event.y;
                pointer.releaseInside = pointer.inside;
            }
        }
        return true;
    }

  public:
    static std::unique_ptr<DebugWindowInput> open(const std::filesystem::path& folder = Authoring::DebugStream::location()) {
        if (folder.empty()) return {};
        auto source = std::make_unique<DebugWindowInput>();
        if (!source->stream_.connect(folder)) return {};
        return source;
    }
    bool poll(WindowInput& input, PointerState& pointer, int width, int height, bool focused) {
        std::ranges::fill(input.pressed, false);
        input.events.clear();
        if (!focused) positioned_ = false;
        pointer = {.x = pointer.x, .y = pointer.y, .drawableWidth = width, .drawableHeight = height,
                   .down = pointer.down, .inside = positioned_ && inside(pointer.x, pointer.y, width, height)};
        auto cancel = [&] {
            std::ranges::fill(input.down, false);
            std::ranges::fill(input.pressed, false);
            input.buttons = 0;
            positioned_ = false;
            pointer = {.drawableWidth = width, .drawableHeight = height};
            focused = false;
            input.events.push_back({.type = InputEventType::FocusLost});
        };
        InputEvent event;
        while (stream_.receive(event)) {
            switch (event.type) {
            case InputEventType::FocusLost: cancel(); continue;
            case InputEventType::KeyDown:
            case InputEventType::KeyUp:
                if (!key(input, event)) continue;
                break;
            case InputEventType::MouseMotion:
            case InputEventType::MouseWheel:
            case InputEventType::MouseDown:
            case InputEventType::MouseUp:
                if (!mouse(input, pointer, event)) continue;
                positioned_ = true;
                break;
            case InputEventType::Text: break;
            default: continue;
            }
            focused = true;
            input.events.push_back(std::move(event));
        }
        if (focused && !stream_.active()) cancel();
        return focused;
    }
};
}
