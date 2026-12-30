#pragma once
#include "ContextMenu.hpp"
#include <utility>

namespace Editor {
inline bool graphContext(const Surface& ui) {
    return ui.mouse.inside && !ui.mouse.down && !ui.mouse.pressed &&
           (ui.gestures.pressed & RightButton) && !(ui.gestures.held & (MiddleButton | LeftButton));
}

// Draw and hit-test the same segment, with a little extra room for thin wires.
inline bool graphStroke(Surface& ui, Box line, unsigned color) {
    ui.fill(line, color);
    return ui.hover({line.x - 3, line.y - 3, line.w + 6, line.h + 6});
}

template<class Action> class GraphMenu {
  public:
    struct Choice { Action action{}; int index{}; };

  private:
    using Item = typename ContextMenu<Choice>::Item;
    ContextMenu<Choice> menu_;
    std::vector<Item> items_;
    std::vector<std::vector<Item>> branches_;

  public:
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }
    void open(const Surface& ui) {
        const auto anchor = ui.absolute({int(ui.mouse.x), int(ui.mouse.y), 1, 1});
        items_.clear();
        branches_.clear();
        menu_.open(anchor.x, anchor.y);
    }
    void add(std::string_view label, Action action, bool enabled = true, std::string_view key = {}, int index = 0) {
        items_.push_back({label, key, {action, index}, enabled});
    }
    void group(std::string_view label, bool enabled, auto build) {
        auto& children = branches_.emplace_back();
        build([&](std::string_view title, Action action, bool allowed, int index) {
            children.push_back({title, {}, {action, index}, allowed});
        });
        items_.push_back({label, {}, {}, enabled && !children.empty(), children});
    }
    Choice draw(Surface& ui, const Window* window) {
        return menu_.draw(ui, window, items_, 230, 55);
    }
    // Studio popups own input for the entire frame, including the click that dismisses them.
    Choice overlay(Surface& ui, Window* window, auto render) {
        if (!active()) {
            render(window);
            return draw(ui, nullptr);
        }
        auto pointer = std::exchange(ui.mouse, {});
        auto gestures = std::exchange(ui.gestures, {});
        render(nullptr);
        ui.mouse = pointer;
        ui.gestures = std::move(gestures);
        if (ui.gestures.pressed & (RightButton | MiddleButton)) close();
        return draw(ui, window);
    }
};
}
