#pragma once
#include <Alpha/Contracts/Window.hpp>
#include <string>

namespace Editor {
struct FieldInput {
    using Key = Alpha::Engine::Key;
    static bool edit(std::string_view field, std::string& draft, bool& selected, auto& window) {
        auto pressed = [&](Key key) { return window.isKeyPressed(key); };
        const bool ctrl = window.isKeyDown(Key::LeftCtrl) || window.isKeyDown(Key::RightCtrl);
        if (ctrl && pressed(Key::A)) {
            selected = true;
            return true;
        }
        if (selected && (pressed(Key::Backspace) || pressed(Key::Delete))) {
            draft.clear();
            selected = false;
            return true;
        }
        if (pressed(Key::Backspace) && !draft.empty()) {
            auto end = draft.size() - 1;
            while (end && (static_cast<unsigned char>(draft[end]) & 192) == 128) --end;
            draft.resize(end);
        }
        if (ctrl) return false;
        const bool canvas = field == "Canvas W" || field == "Canvas H";
        const unsigned limit = canvas ? 10 : field == "Model" ? 95 : 31;
        auto append = [&](char c) {
            if (selected) draft.clear();
            selected = false;
            if (draft.size() < limit) draft += c;
        };
        const bool shift = window.isKeyDown(Key::LeftShift) || window.isKeyDown(Key::RightShift);
        for (int i = 0; i < 10; ++i) {
            const auto digit = i == 0 ? Key::Digit0 : static_cast<Key>(unsigned(Key::Digit1) + i - 1);
            const auto numpad = i == 0 ? Key::Numpad0 : static_cast<Key>(unsigned(Key::Numpad1) + i - 1);
            if (pressed(digit) || pressed(numpad))
                append(!canvas && shift && i == 3 && pressed(digit) ? '#' : char('0' + i));
        }
        if (canvas) return false;
        for (int i = 0; i < 26; ++i)
            if (pressed(static_cast<Key>(unsigned(Key::A) + i)))
                append(char((shift ? 'A' : 'a') + i));
        if (pressed(Key::Space)) append(' ');
        if (pressed(Key::Minus)) append(shift ? '_' : '-');
        if (pressed(Key::NumpadMinus)) append('-');
        if (pressed(Key::Period) || pressed(Key::NumpadPeriod)) append('.');
        if (pressed(Key::Comma)) append(',');
        if (pressed(Key::Slash) || pressed(Key::NumpadDivide)) append('/');
        if (pressed(Key::NonUSHash)) append('#');
        return false;
    }
};
}
