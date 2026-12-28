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
                std::string_view caption = {}, bool highlight = true) {
        options_ = options;
        current_ = current;
        if (ui.button(box, {}, active() || (highlight && current != 0)))
            menu_.open(ui.absolute(box), current);
        else if (active())
            menu_.place(ui.absolute(box));
        ui.text({box.x + 4, box.y, box.w - 21, box.h}, caption.empty() ? options[current] : caption,
                Palette::text, true);
        ui.text({box.x + box.w - 18, box.y, 16, box.h}, active() ? "^" : "v", Palette::secondary, true);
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
