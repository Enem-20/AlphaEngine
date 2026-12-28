#pragma once

#include "Dropdown.hpp"

namespace Editor {
class DropdownButton {
    Dropdown menu_;
    std::span<const std::string_view> options_;
    int current_{};

  public:
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }
    void beginFrame() { options_ = {}; }
    void button(Surface& ui, Box box, std::span<const std::string_view> options, int current,
                std::string_view caption = {}, bool highlight = true, bool enabled = true) {
        if (!enabled || options.empty()) close();
        if (options.empty()) return;
        if (current < 0 || current >= int(options.size())) current = -1;
        options_ = options;
        current_ = current;
        if (ui.button(box, {}, active() || (enabled && highlight && current > 0), enabled))
            menu_.open(ui.absolute(box), std::max(0, current));
        else if (active())
            menu_.place(ui.absolute(box));
        if (caption.empty() && current >= 0) caption = options[current];
        ui.text({box.x + 4, box.y, box.w - 21, box.h}, caption, enabled ? Palette::text : Palette::disabled, true);
        ui.text({box.x + box.w - 18, box.y, 16, box.h}, active() ? "^" : "v",
                enabled ? Palette::secondary : Palette::disabled, true);
    }
    int draw(Surface& ui, Window* window) {
        if (!active()) return -1;
        if (options_.empty()) {
            close();
            return -1;
        }
        const int selected = menu_.draw(ui, options_, current_, window);
        return selected == current_ ? -1 : selected;
    }
};
}
