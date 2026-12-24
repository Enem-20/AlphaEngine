#pragma once
#include <Alpha/Contracts/Window.hpp>
#include <string>

namespace Editor {
struct FieldInput {
    using Key = Alpha::Engine::Key;
    static bool edit(std::string_view field_, std::string& draft_, bool& canvasSelected_, auto& w) {
        auto pressed = [&](Key key) { return w.isKeyPressed(key); };
        bool ctrl = w.isKeyDown(Key::LeftCtrl) || w.isKeyDown(Key::RightCtrl);
        bool canvas = field_ == "Canvas W" || field_ == "Canvas H";
        if (canvas && ctrl && pressed(Key::A)) {
            canvasSelected_ = true;
            return true;
        }
        if (canvas && canvasSelected_ && (pressed(Key::Backspace) || pressed(Key::Delete))) {
            draft_.clear();
            canvasSelected_ = false;
        }
        if (pressed(Key::Backspace) && !draft_.empty()) {
            auto end = draft_.size() - 1;
            while (end && (static_cast<unsigned char>(draft_[end]) & 192) == 128) --end;
            draft_.resize(end);
        }
        bool shift = w.isKeyDown(Key::LeftShift) || w.isKeyDown(Key::RightShift);
        if (ctrl && pressed(Key::A)) draft_.clear();
        if (canvas && !ctrl) {
            for (int i = 0; i < 10; ++i) {
                const auto digit = i == 0 ? Key::Digit0
                    : static_cast<Key>(static_cast<unsigned>(Key::Digit1) + i - 1);
                const auto numpad = i == 0 ? Key::Numpad0
                    : static_cast<Key>(static_cast<unsigned>(Key::Numpad1) + i - 1);
                if (pressed(digit) || pressed(numpad)) {
                    if (canvasSelected_) draft_.clear();
                    canvasSelected_ = false;
                    if (draft_.size() < 10) draft_ += char('0' + i);
                }
            }
        } else if (!ctrl && draft_.size() < 31) {
            for (int i = 0; i < 26; ++i)
                if (pressed(static_cast<Key>(static_cast<unsigned>(Key::A) + i)))
                    draft_ += char((shift ? 'A' : 'a') + i);
            for (int i = 0; i < 10; ++i) {
                const auto digit = i == 0 ? Key::Digit0
                    : static_cast<Key>(static_cast<unsigned>(Key::Digit1) + i - 1);
                if (pressed(digit)) draft_ += char('0' + i);
            }
            if (pressed(Key::Space)) draft_ += ' ';
            if (pressed(Key::Minus)) draft_ += shift ? '_' : '-';
            if (pressed(Key::Period) || pressed(Key::NumpadPeriod)) draft_ += '.';
        }
        return false;
    }
};
}
