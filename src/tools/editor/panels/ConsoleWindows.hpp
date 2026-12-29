#pragma once

#include "ContextMenu.hpp"
#include "FloatingWindow.hpp"
#include "TabDetach.hpp"
#include <array>
#include <optional>
#include <utility>

namespace Editor {
class ConsoleWindows {
    static constexpr std::string_view names[]{"Console", "Output", "Terminal"};
    std::array<std::optional<FloatingWindow>, std::size(names)> windows_;
    TabDetach drag_;
    int pending_{-1}, target_{-1};
    ContextMenu<bool> menu_;

    static int index(std::string_view name) {
        for (int i = 0; i < int(std::size(names)); ++i)
            if (name == names[i]) return i;
        return -1;
    }

  public:
    bool detached(std::string_view name) const {
        const int id = index(name);
        return id >= 0 && windows_[id].has_value();
    }
    void tab(Surface& ui, std::string_view name, Box title) {
        const int id = index(name);
        if (id < 0) return;
        if (!windows_[id]) drag_.begin(ui, title, id);
        else if (title.w >= 44) {
            ui.outline({title.x + title.w - 11, title.y + 3, 8, 7}, Palette::heading);
            ui.fill({title.x + title.w - 10, title.y + 4, 6, 1}, Palette::heading);
        }
        if (ui.hover(title) && (ui.gestures.pressed & RightButton)) {
            drag_.cancel();
            menu_.open(int(ui.mouse.x), int(ui.mouse.y));
            target_ = id;
        }
    }
    void finish(const Surface& ui) {
        if (const int id = drag_.update(ui); id >= 0) pending_ = id;
    }
    bool menuActive() const { return menu_.active(); }
    void closeMenu() { menu_.close(); }
    void drawMenu(Surface& ui, const Window* input) {
        if (!menu_.active()) return;
        const ContextMenu<bool>::Item action{windows_[target_] ? "Dock" : "Open in new window", {}, true};
        if (menu_.draw(ui, input, {&action, 1}, 190)) pending_ = target_;
    }
    bool placeholder(Surface& ui, std::string_view name, Box area) {
        if (!detached(name)) return false;
        if (area.w < 70 || area.h < 28) return true;
        ui.fill(area, Palette::surface);
        const int y = area.y + (area.h - 26) / 2;
        ui.text({area.x + 10, y, area.w - 100, 26}, std::string(name) + " is in a separate window", Palette::secondary);
        if (ui.button({area.x + area.w - 70, y, 65, 26}, "Dock")) pending_ = index(name);
        return true;
    }
    // Creation and destruction happen between frames, never during tab or menu iteration.
    Status draw(Runtime& runtime, const Surface& main, float dt, auto&& content, auto&& reattach) {
        if (const int id = std::exchange(pending_, -1); id >= 0) {
            auto& window = windows_[id];
            if (window) {
                if (auto s = window->dock(); !s) return s;
                window.reset();
                reattach(names[id]);
            } else if (auto s = window.emplace().open(runtime, names[id], 860, 410, 640, 320); !s) {
                window.reset();
                return s;
            }
        }
        for (int i = 0; i < int(windows_.size()); ++i) {
            auto& window = windows_[i];
            if (!window) continue;
            window->style(main);
            auto result = window->draw(dt, [&](Surface& ui, Window* keys, const auto& events, GameFrame&) {
                content(names[i], ui, keys, events);
            });
            if (!result || !window->active()) {
                if (auto closed = window->dock(); !closed && result) result = std::move(closed);
                window.reset();
                reattach(names[i]);
            }
            if (!result) return result;
        }
        return {};
    }
};
} // namespace Editor
