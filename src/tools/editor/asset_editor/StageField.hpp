#pragma once
#include "TextInput.hpp"
#include <functional>

namespace Editor {
class StageField {
    CodeDocument input_;
    int left_{};
    Box box_{};
    std::string key_, original_;
    std::function<Status(std::string)> apply_;

  public:
    std::string error;
    bool inside(const auto& mouse) const { return box_.contains(mouse.x, mouse.y); }
    bool active() const { return bool(apply_); }
    bool cancel() {
        if (!active()) return false;
        apply_ = {};
        error.clear();
        return true;
    }
    bool finish() {
        if (!active()) return true;
        if (original_ != input_.text) {
            if (auto result = apply_(input_.text); !result) {
                error = result.error();
                return false;
            }
        }
        return cancel();
    }
    void handle(const auto& events, auto* window) {
        using Alpha::Engine::Key;
        for (auto& e : events) {
            if (e.key.scancode == Key::Escape) {
                cancel();
                break;
            }
            if (e.key.scancode == Key::Enter || e.key.scancode == Key::NumpadEnter) {
                finish();
                break;
            }
            if (!e.text.empty())
                TextInput::insert(input_, e.text, true);
            else if (auto result = TextInput::edit(input_, e.key, window, true); !result)
                error = result.error();
        }
    }
    void draw(Surface& ui, Box b, std::string label, std::string value, auto apply) {
        int width = std::min(115, b.w / 2);
        ui.text({b.x, b.y, width, b.h}, label);
        b.x += width;
        b.w -= width;
        bool start = ui.click(b) && !active();
        if (start) {
            key_ = label;
            input_ = CodeDocument{};
            left_ = 0;
            original_ = input_.text = value;
            apply_ = std::move(apply);
            error.clear();
        }
        if (active() && label == key_) {
            box_ = ui.absolute(b);
            TextInput::field(ui, b, input_, left_, true, "");
            if (start) {
                input_.anchor = 0;
                input_.move(input_.text.size(), true);
            }
        } else {
            ui.fill(b, 0x202122);
            ui.text({b.x + 5, b.y, b.w - 8, b.h}, value);
        }
    }
};
}
