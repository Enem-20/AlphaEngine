#pragma once

#include "CodeDocument.hpp"
#include "EditorCommand.hpp"
#include "Surface.hpp"
#include <chrono>
#include <optional>

namespace Editor {
class TextInput {
    std::optional<Alpha::Engine::Window> listening_;
    static constexpr int inset = 6;
    static constexpr int advance = MonoFont::advance;
    static int capacity(Box b) { return std::max(1, (b.w - 2 * inset - 1) / advance); }

  public:
    struct KeyEvent {
        Alpha::Engine::Key scancode = Alpha::Engine::Key::Unknown;
        Alpha::Engine::KeyModifier mod{};
        bool repeat{};
        char32_t character{};
    };
    struct Input {
        KeyEvent key;
        std::string text;
    };

    Alpha::Engine::Status listen(bool on, Alpha::Engine::Window* window) {
        if (listening_ && (!on || !window || listening_->id() != window->id())) {
            if (auto status = listening_->setTextInput(false); !status) return status;
            listening_.reset();
        }
        if (on && window && !listening_) {
            if (auto status = window->setTextInput(true); !status) return status;
            listening_ = *window;
        }
        return {};
    }

    std::vector<Input> take(const Alpha::Engine::Window* window) const {
        if (!window) return {};
        auto state = window->input();
        if (!state) return {};
        std::vector<Input> result;
        for (const auto& event : state->events) {
            using Alpha::Engine::InputEventType;
            if (event.type == InputEventType::Text)
                result.push_back({{}, event.text});
            else if (event.type == InputEventType::KeyDown)
                result.push_back({{event.key, event.modifiers, event.repeat, event.character}, {}});
        }
        return result;
    }

    static std::string_view visibleText(Box b, std::string_view text) {
        int cells = capacity(b);
        std::size_t end{};
        while (end < text.size() && text[end] != '\n' && text[end] != '\r') {
            cells -= CodeLines::width(text[end]);
            if (cells < 0) break;
            ++end;
        }
        return text.substr(0, end);
    }

    static void value(Surface& ui, Box b, std::string_view text, unsigned color = Palette::text) {
        ui.text({b.x + inset, b.y, b.w - 10, b.h}, visibleText(b, text), color, false, true);
    }

    static bool field(Surface& ui, Box b, CodeDocument& d, int& left, bool active, std::string_view hint,
                      bool selectAllOnClick = false) {
        ui.cursor(b, CursorShape::Text);
        if (ui.click(b)) {
            active = true;
            if (selectAllOnClick) {
                d.anchor = 0;
                d.move(d.text.size(), true);
            } else {
                const int x = int(ui.mouse.x) - b.x - inset;
                d.move(d.atColumn(0, left + std::max(0, x + advance / 2) / advance));
            }
        }
        ui.fill(b, Palette::field);
        ui.outline(b, active ? Palette::focus : Palette::border);
        const int columns = capacity(b);
        const int caret = d.column(d.cursor);
        left = std::clamp(left, std::max(0, caret - columns), caret);
        if (active && d.anchor != d.cursor) {
            int other = std::clamp(d.column(d.anchor) - left, 0, columns);
            ui.fill({b.x + inset + std::min(caret - left, other) * advance, b.y + 3,
                     std::abs(caret - left - other) * advance, b.h - 6},
                    Palette::accent);
        }
        if (d.text.empty()) value(ui, b, hint, Palette::muted);
        else value(ui, b, std::string_view(d.text).substr(d.atColumn(0, left)));
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (active && elapsed % 1000 < 620)
            ui.fill({b.x + inset + advance * (caret - left), b.y + 4, 1, b.h - 8}, Palette::text);
        return active;
    }

    static void insert(CodeDocument& d, std::string value, bool single) {
        value = CodeDocument::normalize(std::move(value));
        if (single) {
            if (value.size() + d.text.size() - d.selection().size() > 4096) return;
            for (auto& ch : value)
                if (ch == '\n' || ch == '\t') ch = ' ';
        }
        d.replace(std::move(value));
    }

    static Alpha::Engine::Status execute(CodeDocument& d, EditorCommand command,
                                         Alpha::Engine::Window* window, bool single = false) {
        auto p = d.cursor;
        if (command == EditorCommand::SelectAll) {
            d.move(0);
            d.move(d.text.size(), true);
        }
        if (command == EditorCommand::Copy || command == EditorCommand::Cut) {
            if (d.anchor != p) {
                if (!window) return Alpha::Engine::fail("Clipboard unavailable");
                if (auto status = window->setClipboardText(d.selection()); !status) return status;
                if (command == EditorCommand::Cut) d.replace("");
            }
        }
        if (command == EditorCommand::Paste) {
            if (!window) return Alpha::Engine::fail("Clipboard unavailable");
            auto text = window->clipboardText();
            if (!text) return Alpha::Engine::fail(text.error());
            if (!text->empty()) insert(d, std::move(*text), single);
        }
        if (command == EditorCommand::Undo || command == EditorCommand::Redo)
            d.undo(command == EditorCommand::Redo);
        return {};
    }

    static Alpha::Engine::Status edit(CodeDocument& d, const KeyEvent& event,
                                      Alpha::Engine::Window* window, bool single = false) {
        const auto p = d.cursor;
        const auto code = event.scancode;
        const auto modifiers = event.mod;
        using Alpha::Engine::Key;
        using Alpha::Engine::KeyModifier;
        const bool shift = Alpha::Engine::hasModifier(modifiers, KeyModifier::Shift);
        if ((code == Key::Backspace || code == Key::Delete) && !d.editable())
            return Alpha::Engine::fail(d.readOnlyReason());
        if (Alpha::Engine::hasModifier(modifiers, KeyModifier::Control)) {
            if (code == Key::Home || code == Key::End)
                d.move(code == Key::Home ? 0 : d.text.size(), shift);
            if (code == Key::Left || code == Key::Right)
                d.move(d.wordEdge(code == Key::Right), shift);
            if (code == Key::Backspace || code == Key::Delete) {
                if (d.cursor == d.anchor) d.anchor = d.wordEdge(code == Key::Delete);
                d.replace("");
            }
            return execute(d, EditorKeys::edit(code, modifiers), window, single);
        }
        switch (code) {
        case Key::Home:
            d.move(d.begin(p), shift);
            break;
        case Key::End:
            d.move(d.end(p), shift);
            break;
        case Key::Left:
            d.move(d.prev(p), shift);
            break;
        case Key::Right:
            d.move(d.next(p), shift);
            break;
        case Key::Backspace:
        case Key::Delete:
            if (d.anchor == p) d.anchor = code == Key::Delete ? d.next(p) : d.prev(p);
            d.replace("");
            break;
        default:
            break;
        }
        return {};
    }
};
}
