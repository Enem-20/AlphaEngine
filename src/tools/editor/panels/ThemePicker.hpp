#pragma once

#include "Dropdown.hpp"
#include "ThemePreference.hpp"

namespace Editor {
class ThemePicker {
    inline static constexpr auto names = [] {
        std::array<std::string_view, std::size(editorThemes)> result;
        for (unsigned i = 0; i < result.size(); ++i) result[i] = editorThemes[i].name;
        return result;
    }();
    ThemePreference preference_;
    Dropdown menu_;
    int current_{};
    Box anchor_{};

    static void apply(Surface& ui, int index) {
        ui.preset = index ? &editorThemes[index].colors : nullptr;
    }

  public:
    static constexpr int width = 158;
    explicit ThemePicker(Surface& ui, ThemePreference preference = {})
        : preference_(std::move(preference)), current_(preference_.load()) {
        apply(ui, current_);
    }
    void beginFrame() { anchor_ = {}; }
    bool active() const { return menu_.active(); }
    void open() { menu_.open(anchor_, current_); }
    void cancel(Surface& ui) {
        menu_.close();
        apply(ui, current_);
    }
    void button(Surface& ui, bool enabled) {
        const int w = std::min(width - 4, ui.width - 4);
        if (w < 74) return;
        Box box{ui.width - w - 2, ui.height - 21, w, 20};
        anchor_ = ui.absolute(box);
        if (ui.button(box, "", active(), enabled)) open();
        ui.text({box.x + 7, box.y, 44, box.h}, "Theme", Palette::secondary);
        if (w > 115)
            ui.text({box.x + 64, box.y, w - 84, box.h}, names[current_], Palette::text);
        ui.text({box.x + w - 19, box.y, 17, box.h}, active() ? "v" : "^", Palette::muted, true);
    }
    Status draw(Surface& ui, Window* window) {
        Box box = anchor_.w ? anchor_ : Box{ui.width, ui.height, 0, 0};
        box.x += box.w - 206;
        box.w = 206;
        menu_.place(box);
        int selected = menu_.draw(ui, names, current_, window, [&](Box row, int i) {
            const auto& colors = i ? editorThemes[i].colors : ui.projectColors;
            int x = row.x + row.w - 82;
            for (auto role : {Palette::background, Palette::panel, Palette::accent, Palette::focus, Palette::text}) {
                ui.rawFill({x, row.y + 6, 15, 12}, colors[role]);
                x += 15;
            }
            return 84;
        });
        if (selected >= 0 && selected != current_) {
            if (auto status = preference_.save(editorThemes[selected]); !status) {
                cancel(ui);
                return status;
            }
            current_ = selected;
        }
        apply(ui, active() ? menu_.highlighted() : current_);
        return {};
    }
};
}
