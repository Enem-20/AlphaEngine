#pragma once

#include "Dropdown.hpp"
#include "ThemePreference.hpp"
#include <charconv>

namespace Editor {
class ThemePicker {
    inline static constexpr auto names = [] {
        std::array<std::string_view, std::size(editorThemes)> result;
        for (unsigned i = 0; i < result.size(); ++i) result[i] = editorThemes[i].name;
        return result;
    }();
    inline static constexpr auto scales = [] {
        std::array<std::string_view, std::size(editorScales)> result;
        for (unsigned i = 0; i < result.size(); ++i) result[i] = editorScales[i].name;
        return result;
    }();
    ThemePreference preference_;
    Dropdown menu_;
    int current_{}, scaleIndex_{};
    Box anchor_{}, scaleAnchor_{};
    bool scaling_{};
    static constexpr int themeWidth = 158, scaleWidth = 152;

    static void apply(Surface& ui, int index) {
        ui.preset = index ? &editorThemes[index].colors : nullptr;
    }
    void scaleButton(Surface& ui, int right, bool enabled) {
        const int w = std::min(scaleWidth, right) - 4;
        if (w < 60) return;
        const Box box{right - w - 2, ui.height - 21, w, 20};
        scaleAnchor_ = ui.absolute(box);
        if (ui.button(box, "", active() && scaling_, enabled && !active())) {
            scaling_ = true;
            menu_.open(scaleAnchor_, scaleIndex_);
        }
        const int label = w >= 130 ? 45 : 0;
        if (label) ui.text({box.x + 7, box.y, label, box.h}, "Scale", Palette::secondary);
        char value[20] = "Auto ";
        const bool showAuto = !scaleIndex_ && w >= 100;
        auto [end, error] = std::to_chars(value + (showAuto ? 5 : 0), value + sizeof(value) - 1, ui.scalePercent());
        if (error == std::errc{}) {
            *end++ = '%';
            ui.text({box.x + 7 + label, box.y, w - label - 26, box.h}, std::string_view(value, end));
        }
        ui.text({box.x + w - 19, box.y, 17, box.h}, active() && scaling_ ? "v" : "^", Palette::muted, true);
    }
    Status chooseScale(Surface& ui, Window* window) {
        if (!scaleAnchor_.w) {
            cancel(ui);
            return {};
        }
        menu_.place(scaleAnchor_);
        const int selected = menu_.draw(ui, scales, scaleIndex_, window);
        // Reflow only on confirmation. Previewing on hover would move the row under the pointer.
        if (selected >= 0 && selected != scaleIndex_) {
            const auto percent = editorScales[selected].percent;
            if (auto status = preference_.saveScale(percent); !status) return status;
            scaleIndex_ = selected;
            ui.requestedScale = percent;
        }
        return {};
    }

  public:
    static constexpr int width = themeWidth + scaleWidth;
    explicit ThemePicker(Surface& ui, ThemePreference preference = {})
        : preference_(std::move(preference)), current_(preference_.load()) {
        apply(ui, current_);
        ui.requestedScale = preference_.loadScale();
        for (int i = 0; i < int(scales.size()); ++i)
            if (editorScales[i].percent == ui.requestedScale) scaleIndex_ = i;
    }
    void beginFrame() { anchor_ = scaleAnchor_ = {}; }
    bool active() const { return menu_.active(); }
    void open() {
        scaling_ = false;
        menu_.open(anchor_, current_);
    }
    void cancel(Surface& ui) {
        menu_.close();
        apply(ui, current_);
    }
    void button(Surface& ui, bool enabled) {
        // Keep Scale accessible even when a custom status bar is very narrow.
        const int theme = ui.width < 150 ? 0 : std::clamp(ui.width - scaleWidth, 78, themeWidth);
        scaleButton(ui, ui.width - theme, enabled);
        const int w = theme - 4;
        if (w < 74) return;
        Box box{ui.width - w - 2, ui.height - 21, w, 20};
        anchor_ = ui.absolute(box);
        if (ui.button(box, "", active() && !scaling_, enabled && !active())) open();
        ui.text({box.x + 7, box.y, 44, box.h}, "Theme", Palette::secondary);
        if (w > 115)
            ui.text({box.x + 64, box.y, w - 84, box.h}, names[current_], Palette::text);
        ui.text({box.x + w - 19, box.y, 17, box.h}, active() && !scaling_ ? "v" : "^", Palette::muted, true);
    }
    Status draw(Surface& ui, Window* window) {
        if (scaling_) return chooseScale(ui, window);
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
