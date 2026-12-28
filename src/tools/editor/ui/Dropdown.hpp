#pragma once

#include "Surface.hpp"
#include <span>

namespace Editor {
class Dropdown {
    Box anchor_{};
    int selected_{}, first_{}, highlighted_{};
    bool open_{}, keyboard_{};
    float lastX_{}, lastY_{};

  public:
    int highlighted() const { return highlighted_; }
    bool active() const { return open_; }
    void close() { open_ = false; }
    void place(Box box) { anchor_ = box; }
    void open(Box box, int selected) {
        place(box);
        keyboard_ = false;
        highlighted_ = selected_ = selected;
        first_ = selected;
        open_ = true;
    }
    int draw(Surface& ui, std::span<const std::string_view> choices, int current, Window* window) {
        return draw(ui, choices, current, window, [](Box, int) { return 0; });
    }
    int draw(Surface& ui, std::span<const std::string_view> choices, int current, Window* window, auto&& decorate) {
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
        if (ui.mouse.x != lastX_ || ui.mouse.y != lastY_ || ui.mouse.pressed || ui.scroll(box))
            keyboard_ = false;
        lastX_ = ui.mouse.x;
        lastY_ = ui.mouse.y;
        if (step) {
            keyboard_ = true;
            selected_ = (selected_ + count + step) % count;
            first_ = std::clamp(first_, selected_ - rows + 1, selected_);
        }
        const bool accept = window && (window->isKeyPressed(Alpha::Engine::Key::Enter) ||
                                       window->isKeyPressed(Alpha::Engine::Key::NumpadEnter));
        first_ = std::clamp(first_ + ui.scroll(box), 0, count - rows);
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        highlighted_ = selected_;
        const bool pointer = !keyboard_ && ui.hover(box);
        for (int i = first_; i < first_ + rows; ++i) {
            Box item{box.x + 1, box.y + 1 + (i - first_) * row, box.w - 2, row};
            if (pointer && ui.hover(item)) highlighted_ = i;
            if (pointer ? ui.hover(item) : selected_ == i)
                ui.fill(item, Palette::accent);
            if (current == i)
                ui.text({item.x + 6, item.y, 18, row}, "•", Palette::heading);
            const int reserve = decorate(item, i);
            ui.text({item.x + 24, item.y, item.w - 30 - reserve, row}, choices[i]);
            if (ui.click(item)) {
                close();
                return i;
            }
        }
        if (ui.mouse.pressed || accept)
            close();
        return accept ? highlighted_ : -1;
    }
};
}
