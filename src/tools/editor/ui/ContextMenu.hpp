#pragma once
#include "Surface.hpp"
#include <chrono>
#include <span>

namespace Editor {
enum class MenuKey { Up, Down, Left, Right, Accept, Cancel };

namespace popup {
struct List {
    int selected{-1}, offset{};

    void step(int direction, const auto& items) {
        const int count = int(items.size());
        int i = selected < 0 ? (direction > 0 ? -1 : 0) : selected;
        selected = -1;
        for (int n = 0; n < count; ++n) {
            i = (i + direction + count) % count;
            if (items[i].enabled) {
                selected = i;
                break;
            }
        }
    }
};

struct Panel {
    static constexpr int row = 22;
    Box bounds;
    int rows, excess;

    Panel(Box area, int x, int y, int width, int count) {
        rows = std::clamp((area.h - 6) / row, 1, std::max(1, count));
        excess = std::max(0, count - rows);
        int w = std::min(width, area.w), h = std::min(area.h, row * rows + 6);
        bounds = {std::clamp(x, area.x, area.x + area.w - w),
                  std::clamp(y, area.y, area.y + area.h - h), w, h};
    }
    Panel next(Box area, int line, int width, int count) const {
        const int right = area.x + area.w - bounds.x - bounds.w;
        const int left = bounds.x - area.x;
        const bool flip = right < width && left > right;
        int w = std::min(width, std::max(96, flip ? left : right));
        return {area, flip ? bounds.x - w : bounds.x + bounds.w, bounds.y + line * row, w, count};
    }
    Box line(int i) const {
        return {bounds.x + 3, bounds.y + 3 + i * row, bounds.w - (excess ? 10 : 6), row};
    }
    int hit(const Surface& ui, int offset) const {
        for (int i = 0; i < rows; ++i)
            if (ui.hover(line(i))) return offset + i;
        return -1;
    }
    bool scroll(List& list, int delta) const {
        if (delta && excess) {
            list.selected = -1;
            list.offset += delta;
        }
        if (list.selected >= 0)
            list.offset = std::clamp(list.offset, list.selected - rows + 1, list.selected);
        list.offset = std::clamp(list.offset, 0, excess);
        return delta && excess;
    }
    void paint(Surface& ui, const List& list, const auto& items, int shortcut) const {
        ui.fill(bounds, Palette::surface);
        ui.outline(bounds, Palette::divider);
        if (excess) {
            int thumb = (bounds.h - 6) * rows / int(items.size());
            ui.fill({bounds.x + bounds.w - 5, bounds.y + 3 + (bounds.h - 6 - thumb) * list.offset / excess,
                     3, thumb}, Palette::secondary);
        }
        for (int i = list.offset; i < std::min(list.offset + rows, int(items.size())); ++i) {
            const auto& item = items[i];
            Box b = line(i - list.offset);
            if (item.enabled && list.selected == i) ui.fill(b, Palette::accent);
            const bool branch = !item.children.empty();
            const int reserve = branch ? 16 : item.shortcut.empty() ? 0 : shortcut;
            ui.text({b.x + 6, b.y, b.w - reserve - 10, row}, item.title,
                    item.enabled ? Palette::text : Palette::disabled);
            if (reserve) ui.text({b.x + b.w - reserve, b.y, reserve, row}, branch ? ">" : item.shortcut,
                                 item.enabled ? Palette::secondary : Palette::disabled);
        }
    }
};

// Allow a diagonal path to a distant child row without immediately replacing
// the child list. Vertical motion, clicks and a stationary pointer win promptly.
class Aim {
    using Clock = std::chrono::steady_clock;
    Clock::time_point until_{};
    float x_{}, y_{};
  public:
    void start(float x, float y) {
        x_ = x;
        y_ = y;
        until_ = Clock::now() + std::chrono::milliseconds(220);
    }
    bool approaching(Box child, float x, float y) const {
        if (Clock::now() >= until_) return false;
        const float edge = x_ < child.x ? child.x : child.x + child.w;
        const float dx = edge - x_;
        if (!dx) return false;
        const float t = (x - x_) / dx;
        return t > 0 && t < 1 && y >= y_ + (child.y - y_) * t &&
               y <= y_ + (child.y + child.h - y_) * t;
    }
};
} // namespace popup

template<class Command> class ContextMenu {
  public:
    struct Item;
    // Construct the span only after Item is complete. C++26 span's iterator
    // concepts may instantiate Item while checking the range itself.
    struct Submenu {
        const Item* data{};
        std::size_t count{};
        constexpr Submenu() = default;
        constexpr Submenu(const auto& items) : data(std::data(items)), count(std::size(items)) {}
        bool empty() const { return !count; }
    };
    struct Item {
        std::string_view title, shortcut;
        Command action;
        bool enabled{true};
        Submenu children{};
        int childWidth{230};
    };

  private:
    using Items = std::span<const Item>;
    int x_{}, y_{}, branch_{-1};
    bool open_{}, keyboard_{}, inChild_{};
    float lastX_{}, lastY_{};
    popup::List root_, child_;
    popup::Aim aim_;

    void collapse() {
        branch_ = -1;
        inChild_ = false;
        child_ = {};
        aim_ = {};
    }
    Items children(Items items) const {
        if (branch_ < 0 || branch_ >= int(items.size()) || !items[branch_].enabled) return {};
        const auto& child = items[branch_].children;
        return {child.data, child.count};
    }
    void expand(int i, bool focus, Items items) {
        if (branch_ != i) collapse();
        branch_ = root_.selected = i;
        inChild_ = focus;
        if (focus) child_.step(1, children(items));
    }
    static bool enabled(Items items, int i) {
        return i >= 0 && i < int(items.size()) && items[i].enabled;
    }

  public:
    void open(int x, int y) {
        x_ = x;
        y_ = y;
        collapse();
        root_ = {};
        keyboard_ = false;
        open_ = true;
    }
    void close() { open_ = false; }
    bool active() const { return open_; }
    Command key(MenuKey code, Items items) {
        if (!open_) return {};
        keyboard_ = true;
        if (children(items).empty()) collapse();
        if (code == MenuKey::Cancel) { close(); return {}; }
        if (code == MenuKey::Left) { collapse(); return {}; }
        if (code == MenuKey::Down || code == MenuKey::Up) {
            const int step = code == MenuKey::Down ? 1 : -1;
            if (inChild_) child_.step(step, children(items));
            else {
                collapse();
                root_.step(step, items);
            }
            return {};
        }
        if (!inChild_ && enabled(items, root_.selected) && !items[root_.selected].children.empty()) {
            expand(root_.selected, true, items);
            return {};
        }
        if (code == MenuKey::Accept) {
            const auto list = inChild_ ? children(items) : items;
            const int i = inChild_ ? child_.selected : root_.selected;
            if (enabled(list, i)) {
                close();
                return list[i].action;
            }
        }
        return {};
    }
    Command draw(Surface& ui, Box area, Items items, int width = 212, int shortcut = 70) {
        if (!open_) return {};
        area = ui.localVisible(area);
        if (area.w <= 0 || area.h <= 0 || items.empty()) { close(); return {}; }
        popup::Panel panel(area, x_, y_, width, int(items.size()));
        const auto& mouse = ui.mouse;
        if (lastX_ != mouse.x || lastY_ != mouse.y || mouse.pressed || ui.gestures.rows) keyboard_ = false;
        lastX_ = mouse.x;
        lastY_ = mouse.y;
        if (children(items).empty()) collapse();
        auto submenu = [&] {
            return panel.next(area, branch_ - root_.offset, items[branch_].childWidth, int(children(items).size()));
        };
        const bool overChild = branch_ >= 0 && ui.hover(submenu().bounds);
        const bool scrollChild = branch_ >= 0 && ui.scroll(submenu().bounds);
        if (panel.scroll(root_, scrollChild ? 0 : ui.scroll(panel.bounds))) collapse();
        const int hovered = panel.hit(ui, root_.offset);
        if (!keyboard_ && !overChild && hovered >= 0) {
            const bool defer = branch_ >= 0 && hovered != branch_ && !mouse.pressed &&
                               aim_.approaching(submenu().bounds, mouse.x, mouse.y);
            if (!defer) {
                if (branch_ != hovered) collapse();
                root_.selected = hovered;
                inChild_ = false;
                if (enabled(items, hovered)) {
                    if (!items[hovered].children.empty()) {
                        expand(hovered, false, items);
                        aim_.start(mouse.x, mouse.y);
                    } else if (mouse.pressed) {
                        close();
                        return items[hovered].action;
                    }
                }
            }
        }
        panel.paint(ui, root_, items, shortcut);
        if (branch_ >= 0) {
            const auto child = submenu();
            child.scroll(child_, ui.scroll(child.bounds));
            const int i = child.hit(ui, child_.offset);
            if (!keyboard_ && overChild) {
                aim_ = {};
                inChild_ = true;
                child_.selected = i;
                if (mouse.pressed && enabled(children(items), i)) {
                    close();
                    return children(items)[i].action;
                }
            }
            child.paint(ui, child_, children(items), shortcut);
        }
        if (mouse.pressed && !overChild && hovered != branch_) close();
        if (mouse.pressed && !overChild && hovered < 0) close();
        return {};
    }
    // Pass no window on the opening frame so the initiating press is not a dismissal.
    Command draw(Surface& ui, const Alpha::Engine::Window* window, Items items,
                 int width = 212, int shortcut = 70) {
        using Alpha::Engine::Key;
        if (!open_) return {};
        if (window) {
            if ((ui.gestures.pressed & RightButton) || window->isKeyPressed(Key::Escape))
                return key(MenuKey::Cancel, items);
            if (window->isKeyPressed(Key::Left)) key(MenuKey::Left, items);
            if (window->isKeyPressed(Key::Right)) key(MenuKey::Right, items);
            if (window->isKeyPressed(Key::Up)) key(MenuKey::Up, items);
            if (window->isKeyPressed(Key::Down)) key(MenuKey::Down, items);
            if (window->isKeyPressed(Key::Enter) || window->isKeyPressed(Key::NumpadEnter)) {
                auto result = key(MenuKey::Accept, items);
                if (!active()) return result;
            }
        }
        return draw(ui, {0, 0, ui.width, ui.height}, items, width, shortcut);
    }
};
}
