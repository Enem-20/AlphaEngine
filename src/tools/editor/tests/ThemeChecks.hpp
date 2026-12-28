#pragma once

#include "ThemePicker.hpp"

namespace Editor {
inline Status checkThemes(Surface& ui, const std::filesystem::path& file) {
    auto original = ui.projectColors;
    auto* preset = ui.preset;
    ui.begin(nullptr);
    ui.projectColors[Palette::panel] = 0x163728;
    ThemePreference preference(file);
    ThemePicker picker(ui, preference);
    if (ui.preset || ui.color(Palette::panel) != 0x163728 || ui.color(0x34302d) != 0x34302d)
        return fail("Theme changed a project override or an explicit RGB value");
    const int count = int(std::size(editorThemes));
    auto point = [&](int i, bool press) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(ui.width - 90), .y = float(ui.height - 34 - (count - 1 - i) * 24),
                    .pressed = press, .inside = true};
        return picker.draw(ui, nullptr);
    };
    ui.mouse = {.x = float(ui.width - 90), .y = float(ui.height - 10), .pressed = true, .inside = true};
    picker.button(ui, true);
    if (!picker.active() || !point(1, false) || ui.preset != &editorThemes[1].colors ||
        std::filesystem::exists(file))
        return fail("Theme preview saved or skipped a choice");
    ui.mouse.x = 10;
    ui.mouse.pressed = true;
    if (!picker.draw(ui, nullptr) || picker.active() || ui.preset || std::filesystem::exists(file))
        return fail("Clicking outside the theme menu did not undo preview");
    for (int i = 1; i < count; ++i) {
        picker.open();
        if (!point(i, true) || picker.active() || preference.load() != i)
            return fail("Cannot save selected editor theme");
        ThemePicker reopened(ui, preference);
        if (ui.preset != &editorThemes[i].colors || ui.color(Palette::text) == ui.color(Palette::panel))
            return fail("Cannot restore selected editor theme");
    }
    ui.projectColors[Palette::panel] = 0x654321;
    picker.open();
    if (!point(0, true) || ui.preset || ui.color(Palette::panel) != 0x654321 || preference.load())
        return fail("Returning to the project theme ignored a changed layout");
    if (!writeDocumentFile(file, "unknown") || preference.load())
        return fail("Unknown theme should fall back to project colors");
    picker = ThemePicker(ui, ThemePreference(file / "blocked"));
    ui.begin(nullptr);
    picker.button(ui, true);
    picker.open();
    if (point(1, true) || picker.active() || ui.preset)
        return fail("Cannot cancel theme after write failure");
    ui.projectColors = original;
    ui.preset = preset;
    ui.begin(nullptr);
    return {};
}
}
