#pragma once
#include "Surface.hpp"
#include <span>

namespace Editor {
enum class MenuKey { Up, Down, Accept, Cancel };
template<class Command> class ContextMenu {
  public:
    struct Item {
        std::string_view title, shortcut;
        Command action;
        bool enabled{true};
    };

  private:
    int x_{}, y_{}, selected_{-1}, offset_{};
    bool open_{};
    static constexpr int row = 22;

  public:
    void open(int x, int y) {
        x_ = x;
        y_ = y;
        selected_ = -1;
        offset_ = 0;
        open_ = true;
    }
    void close() { open_ = false; }
    bool active() const { return open_; }
    Command key(MenuKey code, std::span<const Item> items) {
        if (!open_) return {};
        if (code == MenuKey::Down || code == MenuKey::Up) {
            int count = int(items.size());
            int step = code == MenuKey::Down ? 1 : -1;
            if (selected_ < 0) selected_ = step > 0 ? -1 : 0;
            for (int i = 0; i < count; ++i) {
                selected_ = (selected_ + step + count) % count;
                if (items[selected_].enabled) break;
            }
            return {};
        }
        close();
        if (code == MenuKey::Accept && selected_ >= 0 && selected_ < int(items.size()) &&
            items[selected_].enabled)
            return items[selected_].action;
        return {};
    }
    Command draw(Surface& ui, Box area, std::span<const Item> items, int width = 212, int shortcut = 70) {
        if (!open_) return {};
        area = ui.localVisible(area);
        if (area.w <= 0 || area.h <= 0) { close(); return {}; }
        const int rows = std::clamp((area.h - 6) / row, 1, std::max(1, int(items.size())));
        int w = std::min(width, area.w), h = row * rows + 6;
        Box box{std::clamp(x_, area.x, area.x + area.w - w),
                std::clamp(y_, area.y, area.y + std::max(0, area.h - h)), w, h};
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        const int excess = std::max(0, int(items.size()) - rows);
        if (int scroll = ui.scroll(box); scroll && excess) {
            selected_ = -1;
            offset_ += scroll;
        }
        if (selected_ >= 0) offset_ = std::clamp(offset_, selected_ - rows + 1, selected_);
        offset_ = std::clamp(offset_, 0, excess);
        if (excess) {
            int thumb = (h - 6) * rows / int(items.size());
            ui.fill({box.x + w - 5, box.y + 3 + (h - 6 - thumb) * offset_ / excess, 3, thumb}, Palette::secondary);
        }
        for (int i = offset_; i < std::min(offset_ + rows, int(items.size())); ++i) {
            const auto& item = items[i];
            Box b{box.x + 3, box.y + 3 + (i - offset_) * row, w - (excess ? 10 : 6), row};
            if (item.enabled && (selected_ == i || (selected_ < 0 && ui.hover(b)))) ui.fill(b, Palette::accent);
            const int reserve = item.shortcut.empty() ? 0 : shortcut;
            ui.text({b.x + 6, b.y, w - reserve - 18, row}, item.title, item.enabled ? Palette::text : Palette::disabled);
            if (reserve) ui.text({b.x + w - reserve - 7, b.y, reserve, row}, item.shortcut, item.enabled ? Palette::secondary : Palette::disabled);
            if (ui.click(b) && item.enabled) {
                close();
                return item.action;
            }
        }
        if (ui.mouse.pressed) close();
        return {};
    }
    // Pass no window on the opening frame so the initiating press is not a dismissal.
    Command draw(Surface& ui, const Alpha::Engine::Window* window, std::span<const Item> items,
                 int width = 212, int shortcut = 70) {
        using Alpha::Engine::Key;
        if (!open_) return {};
        if (window) {
            if ((ui.gestures.pressed & RightButton) || window->isKeyPressed(Key::Escape))
                return key(MenuKey::Cancel, items);
            if (window->isKeyPressed(Key::Up)) key(MenuKey::Up, items);
            if (window->isKeyPressed(Key::Down)) key(MenuKey::Down, items);
            if (window->isKeyPressed(Key::Enter) || window->isKeyPressed(Key::NumpadEnter))
                return key(MenuKey::Accept, items);
        }
        return draw(ui, {0, 0, ui.width, ui.height}, items, width, shortcut);
    }
};
}
