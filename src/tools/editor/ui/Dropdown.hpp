#pragma once

#include "DropdownList.hpp"
#include <span>

namespace Editor {
class Dropdown {
    Box anchor_{};
    DropdownList list_;
    bool open_{};

  public:
    int highlighted() const { return list_.highlighted(); }
    bool active() const { return open_; }
    void close() { open_ = false; }
    void place(Box box) { anchor_ = box; }
    void open(Box box, int selected) {
        place(box);
        list_.open(selected);
        open_ = true;
    }
    int draw(Surface& ui, std::span<const std::string_view> choices, int current, Window* window) {
        return draw(ui, choices, current, window, [](Box, int) { return 0; });
    }
    int draw(Surface& ui, std::span<const std::string_view> choices, int current, Window* window, auto&& decorate) {
        constexpr int row = 24, margin = 4;
        const int count = int(choices.size());
        const Box area = ui.localVisible({0, 0, ui.width, ui.height});
        const int below = area.y + area.h - margin - (anchor_.y + anchor_.h);
        const int above = anchor_.y - area.y - margin;
        const bool down = below >= count * row + 2 || below >= above;
        const int rows = std::min(count, std::max(0, ((down ? below : above) - 2) / row));
        const auto anchor = ui.localVisible(anchor_);
        if (!rows || area.w <= margin * 2 || !anchor.w || !anchor.h) {
            close();
            return -1;
        }
        const int reserveTrack = rows < count ? ScrollBar::thickness : 0;
        const int width = std::min(std::max(145, anchor_.w) + reserveTrack, area.w - margin * 2);
        const Box box{std::clamp(anchor_.x, area.x + margin, area.x + area.w - width - margin),
                      down ? anchor_.y + anchor_.h : anchor_.y - rows * row - 2, width, rows * row + 2};
        if (window && window->isKeyPressed(Alpha::Engine::Key::Escape)) {
            close();
            return -1;
        }
        if (window) {
            using Key = Alpha::Engine::Key;
            for (auto code : {Key::Up, Key::Down, Key::PageUp, Key::PageDown, Key::Home, Key::End})
                if (window->isKeyPressed(code)) list_.key(code);
        }
        const bool accept = window && (window->isKeyPressed(Alpha::Engine::Key::Enter) ||
                                       window->isKeyPressed(Alpha::Engine::Key::NumpadEnter));
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        const Box content = list_.draw(ui, {box.x + 1, box.y + 1, box.w - 2, box.h - 2}, rows, count);
        for (int i = list_.first(); i < list_.first() + rows; ++i) {
            Box item{content.x, content.y + (i - list_.first()) * row, content.w, row};
            if (list_.highlighted() == i) ui.fill(item, Palette::accent);
            if (current == i)
                ui.text({item.x + 6, item.y, 18, row}, "•", Palette::heading);
            const int reserve = decorate(item, i);
            ui.text({item.x + 24, item.y, item.w - 30 - reserve, row}, choices[i]);
            if (ui.click(item)) {
                close();
                return i;
            }
        }
        if ((ui.mouse.pressed && !list_.dragging()) || accept)
            close();
        return accept ? highlighted() : -1;
    }
};
}
