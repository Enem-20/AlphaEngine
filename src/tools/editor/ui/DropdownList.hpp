#pragma once

#include "ScrollBar.hpp"

namespace Editor {
// Both inspector popups and floating dropdowns use this row viewport. The owner draws
// its own labels and handles confirmation, so no copies of the option strings are needed.
class DropdownList {
    using Key = Alpha::Engine::Key;
    ScrollBar bar_;
    int first_{}, selected_{}, highlighted_{};
    bool keyboard_{};
    float lastX_{}, lastY_{};
    Key pending_{};

  public:
    int first() const { return first_; }
    int highlighted() const { return highlighted_; }
    bool dragging() const { return bar_.dragging(); }
    void open(int selected) {
        *this = {};
        first_ = highlighted_ = selected_ = std::max(0, selected);
    }
    void key(Key value) {
        switch (value) {
        case Key::Down: case Key::Up: case Key::Home: case Key::End:
        case Key::PageUp: case Key::PageDown: pending_ = value; break;
        default: break;
        }
    }
    // A text field can receive several keys (including Enter) before its
    // next draw. Apply navigation in order when the viewport is known.
    void navigate(Key value, int rows, int count) {
        if (rows <= 0 || count <= 0) return;
        selected_ = std::min(selected_, count - 1);
        switch (value) {
        case Key::Up: selected_ = selected_ ? selected_ - 1 : count - 1; break;
        case Key::Down: selected_ = (selected_ + 1) % count; break;
        case Key::Home: selected_ = 0; break;
        case Key::End: selected_ = count - 1; break;
        case Key::PageUp: selected_ = std::max(0, selected_ - rows); break;
        case Key::PageDown: selected_ = std::min(count - 1, selected_ + rows); break;
        default: return;
        }
        keyboard_ = true;
        highlighted_ = selected_;
        bar_.cancel();
    }
    // Counts are in whole rows. Return the usable region excluding the track.
    Box draw(Surface& ui, Box area, int rows, int count) {
        if (rows <= 0 || count <= 0) { open(0); return {}; }
        const int wheel = ui.scroll(area);
        if (ui.mouse.x != lastX_ || ui.mouse.y != lastY_ || ui.mouse.pressed || wheel)
            keyboard_ = false;
        lastX_ = ui.mouse.x;
        lastY_ = ui.mouse.y;
        selected_ = std::min(selected_, count - 1);
        first_ = std::clamp(first_ + wheel, 0, std::max(0, count - rows));
        if (pending_ != Key::Unknown) {
            navigate(pending_, rows, count);
            pending_ = Key::Unknown;
        }
        if (keyboard_) first_ = std::clamp(first_, selected_ - rows + 1, selected_);
        if (count > rows && area.w > ScrollBar::thickness) {
            bar_.vertical(ui, area, rows, count, first_);
            area.w -= ScrollBar::thickness;
        } else bar_.cancel();
        selected_ = std::clamp(selected_, first_, std::min(count, first_ + rows) - 1);
        highlighted_ = selected_;
        if (!keyboard_ && !dragging() && ui.hover(area)) {
            const int hovered = int(ui.mouse.y - area.y) * rows / area.h;
            highlighted_ = std::min(count - 1, first_ + hovered);
        }
        return area;
    }
};
}
