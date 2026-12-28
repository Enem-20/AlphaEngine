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
    int x_{}, y_{}, selected_{-1};
    bool open_{};
    static constexpr int row = 22;

  public:
    void open(int x, int y) {
        x_ = x;
        y_ = y;
        selected_ = -1;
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
        int w = std::min(width, area.w), h = row * int(items.size()) + 6;
        Box box{std::clamp(x_, area.x, area.x + area.w - w),
                std::clamp(y_, area.y, area.y + std::max(0, area.h - h)), w, h};
        ui.fill(box, Palette::surface);
        ui.outline(box, Palette::divider);
        for (int i = 0; i < int(items.size()); ++i) {
            const auto& item = items[i];
            Box b{box.x + 3, box.y + 3 + i * row, w - 6, row};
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
};
}
