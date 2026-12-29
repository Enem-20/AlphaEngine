#pragma once

#include "ThemePicker.hpp"

namespace Editor {
inline Status checkCompactText() {
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    for (int percent : {75, 90, 100}) {
        ui.requestedScale = percent;
        ui.begin(nullptr);
        // The syntax run starts between physical pixels at both compact scales.
        constexpr int x = 13;
        ui.text({x, 10, 1000, 20}, "&&", Palette::text, false, true);
        if (auto result = ui.finish(); !result) return result;
        bool matched{};
        runtime->each<UI::Text, UI::RectTransform>([&](const UI::Text& text, const UI::RectTransform& rect) {
            if (text.text != "&&") return;
            const float expected = percent == 75 ? 11.f : percent == 90 ? 13.f : MonoFont::size;
            if (text.size != expected) return;
            if (percent == 100) {
                matched = text.cellWidth == 0 && text.font == MonoFont::path;
                return;
            }
            for (int col = 0; col < 100; ++col) {
                const auto caret = ui.pixels({x + col * MonoFont::advance, 10, 1, 20});
                if (std::round(rect.x + col * text.cellWidth) != caret.x) return;
            }
            matched = true;
        });
        if (!matched) return fail("Scaled monospace text drifted from the editor caret");
    }
    return {};
}

inline Status checkDisplayScale() {
    DisplayScale scale;
    for (auto [w, h, percent] : {std::array{1280, 720, 100}, {1920, 1080, 100},
                                 {2560, 1440, 125}, {3840, 2160, 200}}) {
        scale.fit(w, h, 0);
        auto full = scale.pixels({0, 0, scale.width(), scale.height()});
        if (scale.percent() != percent || full.w != w || full.h != h)
            return fail("Automatic editor scale does not cover the drawable");
    }
    scale.fit(1360, 810, 300);
    if (scale.width() < 1024 || scale.height() < 600) return fail("Small window lost scale controls");
    scale.fit(3840, 2160, 300);
    if (scale.percent() != 300) return fail("Scale limited in a large window");
    scale.fit(1921, 1081, 125);
    const auto first = scale.pixels({0, 7, 117, 32});
    const auto next = scale.pixels({117, 7, 30, 32});
    if (first.w != next.x || next.h != first.h) return fail("Rounding left gaps between editor panels");
    scale.fit(1920, 1080, 150);
    PointerState pointer{.x = 450, .y = 300, .pressX = 30, .pressY = 60, .releaseX = 420, .releaseY = 360};
    scale.logical(pointer);
    if (pointer.x != 300 || pointer.y != 200 || pointer.pressX != 20 || pointer.pressY != 40 ||
        pointer.releaseX != 280 || pointer.releaseY != 240 || pointer.drawableWidth != 1280 ||
        pointer.drawableHeight != 720) return fail("Scaled drag uses inconsistent coordinates");
    GameFrame frame;
    if (!frame.fill(11, 20, 40, 60, 0xffffff) || !frame.fill(20, 40, 100, 120, 0xffffff))
        return fail("Cannot emit scaled preview");
    scale.present(frame, 1);
    const auto result = frame.frame();
    if (result.count != 2 || result.commands[0].points[0].x != 11 ||
        result.commands[1].points[0].x != 30 || result.commands[1].points[2].y != 240)
        return fail("Scale affected commands outside the editor preview");
    frame.setLayer(1, DrawCommand::Layer::Window);
    scale.present(frame, 0);
    if (result.commands[0].points[0].x != 17 || result.commands[1].points[0].x != 30)
        return fail("Main window rescaled a detached preview");
    return checkCompactText();
}

inline Status checkThemes(Surface& ui, const std::filesystem::path& file) {
    if (auto status = checkDisplayScale(); !status) return status;
    auto original = ui.projectColors;
    auto* preset = ui.preset;
    const int originalScale = ui.requestedScale;
    ui.begin(nullptr);
    ui.projectColors[Palette::panel] = 0x163728;
    ThemePreference preference(file);
    ThemePicker picker(ui, preference);
    ui.begin(nullptr);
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

    auto openScale = [&](bool enabled) {
        ui.begin(nullptr);
        picker.beginFrame();
        ui.mouse = {.x = float(ui.width - 220), .y = float(ui.height - 10), .pressed = true, .inside = true};
        picker.button(ui, enabled);
    };
    auto scaleRow = [&](int index, bool press) {
        constexpr int count = int(std::size(editorScales));
        ui.mouse = {.x = float(ui.width - 220), .y = float(ui.height - 34 - (count - 1 - index) * 24),
                    .pressed = press, .inside = true};
        return picker.draw(ui, nullptr);
    };
    openScale(false);
    if (picker.active()) return fail("Disabled scale menu accepted input");
    openScale(true);
    if (!picker.active() || !scaleRow(5, false) || ui.requestedScale || preference.loadScale())
        return fail("Scale changed before confirmation");
    picker.cancel(ui);
    if (picker.active() || ui.requestedScale) return fail("Canceled scale still active");
    openScale(true);
    if (!scaleRow(5, true) || picker.active() || ui.requestedScale != 125 || preference.loadScale() != 125)
        return fail("Scale selection failed");
    if (!preference.save(editorThemes[1]) || preference.saveScale(101))
        return fail("Editor accepted unsupported scale");
    ui.requestedScale = 0;
    picker = ThemePicker(ui, preference);
    if (ui.requestedScale != 125 || ui.preset != &editorThemes[1].colors)
        return fail("Theme and scale did not persist independently");
    openScale(true);
    if (ui.scalePercent() != 125 || ui.width != 1088 || ui.height != 648)
        return fail("New frame did not adopt the editor scale");
    if (!scaleRow(0, true) || picker.active() || ui.requestedScale || preference.loadScale() || preference.load() != 1)
        return fail("Returning to automatic scale changed theme");
    if (!writeDocumentFile(file.parent_path() / "scale", "125bad") || preference.loadScale())
        return fail("Malformed scale did not fall back to Auto");
    picker = ThemePicker(ui, ThemePreference(file / "blocked"));
    openScale(true);
    if (scaleRow(5, true) || picker.active() || ui.requestedScale)
        return fail("Scale applied despite a failed preference write");
    ui.begin(nullptr);
    picker.button(ui, true);
    picker.open();
    if (point(1, true) || picker.active() || ui.preset)
        return fail("Cannot cancel theme after write failure");
    ui.projectColors = original;
    ui.preset = preset;
    ui.requestedScale = originalScale;
    ui.begin(nullptr);
    return {};
}
}
