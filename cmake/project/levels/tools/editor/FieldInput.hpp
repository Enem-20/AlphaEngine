#pragma once
#include <SDL3/SDL.h>
#include <string>
namespace Editor {
struct FieldInput {
    static bool edit(std::string_view field_, std::string& draft_, bool& canvasSelected_, auto& w) {
        auto pressed = [&](int key) { return w.isKeyPressed(key); };
        bool ctrl = w.isKeyDown(SDL_SCANCODE_LCTRL) || w.isKeyDown(SDL_SCANCODE_RCTRL);
        bool canvas = field_ == "Canvas W" || field_ == "Canvas H";
        if (canvas && ctrl && pressed(SDL_SCANCODE_A)) {
            canvasSelected_ = true;
            return true;
        }
        if (canvas && canvasSelected_ && (pressed(SDL_SCANCODE_BACKSPACE) || pressed(SDL_SCANCODE_DELETE))) {
            draft_.clear();
            canvasSelected_ = false;
        }
        if (pressed(42) && !draft_.empty()) {
            auto end = draft_.size() - 1;
            while (end && (static_cast<unsigned char>(draft_[end]) & 192) == 128) --end;
            draft_.resize(end);
        }
        bool shift = w.isKeyDown(225) || w.isKeyDown(229);
        if (ctrl && pressed(4)) draft_.clear();
        if (canvas && !ctrl) {
            for (int i = 0; i < 10; ++i) {
                if (pressed(i ? SDL_SCANCODE_1 + i - 1 : SDL_SCANCODE_0) ||
                    pressed(i ? SDL_SCANCODE_KP_1 + i - 1 : SDL_SCANCODE_KP_0)) {
                    if (canvasSelected_) draft_.clear();
                    canvasSelected_ = false;
                    if (draft_.size() < 10) draft_ += char('0' + i);
                }
            }
        } else if (!ctrl && draft_.size() < 31) {
            for (int k = 4; k < 30; ++k)
                if (pressed(k)) draft_ += char((shift ? 'A' : 'a') + k - 4);
            for (int k = 30; k < 40; ++k)
                if (pressed(k)) draft_ += shift && k == 32 ? '#' : char('0' + (k - 29) % 10);
            if (pressed(44)) draft_ += ' ';
            if (pressed(45)) draft_ += shift ? '_' : '-';
            if (pressed(55) || pressed(99)) draft_ += '.';
        }
        return false;
    }
};
}
