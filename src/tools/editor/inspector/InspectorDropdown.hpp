#pragma once

#include "Surface.hpp"
#include <span>

namespace Editor {
class InspectorDropdown {
    Box anchor_{};
    int selected_{}, first_{}, highlighted_{};
    bool open_{};

  public:
    int highlighted() const { return highlighted_; }
    bool active() const { return open_; }
    void close() { open_ = false; }
    void place(Box box) { anchor_ = box; }
    void open(Box box, int selected) {
        place(box);
        selected_ = selected;
        first_ = selected;
        open_ = true;
    }
    int draw(Surface& ui, std::span<const std::string_view> choices, int current, Window* window) {
        constexpr int row = 24, margin = 4;
        const int count = int(choices.size());
        const int below = ui.height - margin - (anchor_.y + anchor_.h);
        const int above = anchor_.y - margin;
        const bool down = below >= count * row + 2 || below >= above;
        const int rows = std::min(count, std::max(0, ((down ? below : above) - 2) / row));
        if (!rows || ui.width <= margin * 2) {
            close();
            return -1;
        }
        const int width = std::clamp(anchor_.w, std::min(145, ui.width - margin * 2), ui.width - margin * 2);
        const Box box{std::clamp(anchor_.x, margin, ui.width - width - margin),
                      down ? anchor_.y + anchor_.h : anchor_.y - rows * row - 2, width, rows * row + 2};
        if (window && window->isKeyPressed(Alpha::Engine::Key::Escape)) {
            close();
            return -1;
        }
        const int step = window ? int(window->isKeyPressed(Alpha::Engine::Key::Down)) -
                                      int(window->isKeyPressed(Alpha::Engine::Key::Up)) : 0;
        if (step) {
            selected_ = (selected_ + count + step) % count;
            first_ = std::clamp(first_, selected_ - rows + 1, selected_);
        }
        if (window && (window->isKeyPressed(Alpha::Engine::Key::Enter) ||
                       window->isKeyPressed(Alpha::Engine::Key::NumpadEnter))) {
            close();
            return selected_;
        }
        first_ = std::clamp(first_ + ui.scroll(box), 0, count - rows);
        ui.fill(box, Palette::surface);
        ui.outline(box, 0x626469);
        highlighted_ = selected_;
        const bool pointer = ui.hover(box);
        for (int i = first_; i < first_ + rows; ++i) {
            Box item{box.x + 1, box.y + 1 + (i - first_) * row, box.w - 2, row};
            if (ui.hover(item)) highlighted_ = i;
            if (ui.hover(item) || (!pointer && selected_ == i))
                ui.fill(item, Palette::accent);
            if (current == i)
                ui.text({item.x + 6, item.y, 18, row}, "•", Palette::heading);
            ui.text({item.x + 24, item.y, item.w - 30, row}, choices[i]);
            if (ui.click(item)) {
                close();
                return i;
            }
        }
        if (ui.mouse.pressed)
            close();
        return -1;
    }
};
}
