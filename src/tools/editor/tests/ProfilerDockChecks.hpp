#pragma once

#include "ConsoleDock.hpp"
#include "EditorStyle.hpp"
#include "WorldProfileChecks.hpp"

namespace Editor {
inline Status checkTabDetach(Surface& ui, const EditorFrame& frame) {
    auto it = frame.drawing.dockTitles.find("Console");
    if (it == frame.drawing.dockTitles.end() || !frame.drawing.dockTitles.contains("Output") ||
        !frame.drawing.dockTitles.contains("Terminal")) return fail("Missing dock tab hit targets");
    Box tab = it->second;
    TabDetach gesture;
    auto drag = [&](float dx, float dy) {
        ui.mouse = {.x=float(tab.x+3), .y=float(tab.y+3), .down=true, .pressed=true, .inside=true};
        gesture.begin(ui, tab, 7);
        if (gesture.update(ui) != -1) return -2;
        ui.mouse = {.x=ui.mouse.x+dx, .y=ui.mouse.y+dy, .released=true, .inside=true};
        return gesture.update(ui);
    };
    if (drag(0, 0) != -1 || drag(0,-5) != -1 || drag(105,0) != -1 || drag(0,-45) != 7 ||
        gesture.update(ui) != -1) return fail("Tab click, drag threshold or release mismatch");
    ui.mouse = {.pressed=true, .released=true, .pressX=float(tab.x+7), .pressY=float(tab.y+4),
                .releaseX=-45, .releaseY=float(tab.y+4), .hasEdgePositions=true, .pressInside=true};
    gesture.begin(ui, tab, 2);
    if (gesture.update(ui) != 2) return fail("Missed quick tab drag beyond the editor window");
    ConsoleWindows windows;
    ui.mouse = {.x=float(tab.x+3), .y=float(tab.y+3), .inside=true};
    ui.gestures.pressed = RightButton;
    windows.tab(ui, "Console", tab);
    if (!windows.menuActive()) return fail("Right-clicking the Console tab did not open its menu");
    windows.closeMenu();
    ui.begin(nullptr);
    return {};
}

inline Status checkProfilerDock(Surface& ui, Runtime& runtime, const std::filesystem::path& path, auto frame) {
    if (auto result = checkWorldProfiler(); !result) return result;
    ui.begin(nullptr);
    auto source = readDocumentFile(EditorStyleSource::initial());
    if (!source) return fail(source.error());
    auto initial = frame();
    EditorLayoutVM::Layout layout;
    if (auto status = layout.open(*source, &initial); !status) return status;
    auto refresh = [&](EditorFrame& current) { return layout.update(1.f / 60, &current); };
    if (auto status = refresh(initial); !status) return status;
    if (auto status = checkTabDetach(ui, initial); !status) return status;
    auto tab = std::ranges::find_if(initial.drawing.items, [](const auto& item) {
        return item.kind == "Button" && item.text == "Profiler";
    });
    if (tab == initial.drawing.items.end() || !initial.pane("Console").w)
        return fail("Missing Profiler tab in the workspace");
    auto click = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .inside = true};
    };
    click(tab->box.x + 3, tab->box.y + 4);
    auto selected = frame();
    if (auto status = refresh(selected); !status) return status;
    const auto pane = selected.pane("Profiler");
    if (!pane.w || selected.pane("Console").w || selected.drawing.dockTab != "Profiler")
        return fail("Profiler click did not switch the active pane");
    Output logs;
    if (auto status = DockPreference{}.save(path); !status) return status;
    ConsoleDock dock(ui, logs, path.parent_path(), path);
    dock.drawPanes(selected, nullptr, false);
    click(pane.x + 18, pane.y + 9);
    dock.drawPanes(selected, nullptr, false);
    {
        auto capture = dock.profile(runtime);
        auto zone = FrameProfiler::zone(runtime, "Tests", "Capture");
    }
    click(pane.x + pane.w - 45, pane.y + 54);
    dock.drawPanes(selected, nullptr, false);
    click(pane.x + 173, pane.y + 12);
    dock.drawPanes(selected, nullptr, false);
    if (auto status = dock.save(); !status) return status;
    if (DockPreference::load(path) != DockPreference{"Profiler", "GPU", true})
        return fail("Profiler recording, sort or view selection was lost");
    ui.begin(nullptr);
    ConsoleDock restored(ui, logs, path.parent_path(), path);
    auto legacy = frame();
    restored.prepare(legacy);
    constexpr auto oldLayout = "editor:layout(Tabs{Console{},Output{},Terminal{}})";
    if (auto status = EditorStyle::checkFrame(oldLayout, legacy); !status) return status;
    if (!legacy.pane("Profiler").w || legacy.pane("Console").w)
        return fail("Saved profiler pane missing from an older layout");
    auto shortcut = frame();
    shortcut.terminalToggle = true;
    if (auto status = refresh(shortcut); !status) return status;
    if (!shortcut.pane("Terminal").w || shortcut.pane("Profiler").w)
        return fail("Terminal shortcut stopped working after profiling");
    if (!restored.activate("Output")) return fail("Output action was rejected");
    auto output = frame();
    restored.prepare(output);
    if (auto status = refresh(output); !status) return status;
    if (!output.pane("Output").w) return fail("Output action did not switch tabs");
    if (!restored.activate("Profiler")) return fail("Profiler action was rejected");
    auto small = frame();
    restored.prepare(small);
    ui.width = 300;
    if (auto status = EditorStyle::checkFrame(
            "editor:layout(Tabs{Console{},Output{},Terminal{},Profiler{},History{},Panel{text='Tools'}})", small); !status)
        return status;
    if (small.pane("Profiler").w != 300 || small.drawing.items.size() != 7 ||
        small.drawing.items.back().box.x + small.drawing.items.back().box.w > ui.width)
        return fail("Narrow tabs overlap or duplicate the profiler");
    ProfilerPanel panel;
    panel.builds({{"PS1", "test", {}, BuildMemory{2097152, 1048576, 262144}}});
    for (std::string_view view : {"Memory", "Build", "World"}) {
        ui.begin(nullptr);
        panel.restore(view, false);
        if (panel.view() != view) return fail("Missing memory view");
        panel.draw(ui, {0, 0, 270, 240});
        if (auto status = ui.finish(); !status) return status;
    }
    ui.begin(nullptr);
    return {};
}
}
