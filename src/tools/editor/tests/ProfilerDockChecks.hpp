#pragma once

#include "ConsoleDock.hpp"
#include "EditorStyle.hpp"
#include "ProfilerChecks.hpp"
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
    if (auto status = checkProfileTimeline(path.parent_path() / "test-timeline.json"); !status) return status;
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
    {
        // Simulate a prelude that does not know about hideConsole or dockTitle.
        constexpr auto legacyRow = R"(
            function Draw(e)
                local active = e.state.dockTab
                if e:button(25,50,57,24,"Con") then active="Console" end
                if e:button(84,50,71,24,"Output") then active="Output" end
                if e:button(157,50,80,24,"Term") then active="Terminal" end
                if e:button(239,50,90,24,"Profiler") then active="Profiler" end
                e.state.dockTab = active
                e:button(331,50,60,24,"Other")
            end
        )";
        for (int x : {30, 110}) {
            click(x, 58);
            auto compact = frame();
            compact.hiddenDockTabs = {.console = true, .terminal = true};
            if (auto status = EditorStyle::checkFrame(legacyRow, compact); !status) return status;
            const auto& layout = compact.drawing;
            auto output = layout.dockTitles.find("Output");
            if (output == layout.dockTitles.end() || output->second.x != 25 || layout.dockTitles.size() != 1 ||
                layout.dockTab != (x == 30 ? "Output" : "Profiler") ||
                layout.items.empty() || layout.items.back().box.x != 331)
                return fail("Legacy tab compaction lost hit targets or moved unrelated controls");
        }
        ui.begin(nullptr);
    }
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
    {
        ConsoleDock moved(ui, logs, path.parent_path(), path);
        moved.activate("Console");
        moved.relocated("Console", true);
        auto remaining = frame();
        moved.prepare(remaining);
        if (auto status = refresh(remaining); !status) return status;
        if (remaining.pane("Console").w || !remaining.pane("Output").w ||
            remaining.drawing.dockTitles.contains("Console") || moved.activate("Console"))
            return fail("A relocated console remained in its original panel");
        bool sawOutput{}, sawTerminal{}, sawConsole{};
        moved.trackTabs([&](std::string_view name, Box box) {
            if (box.w <= 0 || box.h <= 0) return;
            sawOutput |= name == "Output";
            sawTerminal |= name == "Terminal";
            sawConsole |= name == "Console";
        });
        moved.drawPanes(remaining, nullptr, false);
        if (!sawOutput || !sawTerminal || sawConsole) return fail("Wrong set of movable tab headers");

        constexpr Box area{30, 60, 450, 200};
        click(area.x + 48, area.y + area.h - 12);
        moved.drawRelocated("Console", area, nullptr, {}, false);
        if (moved.focused() || !moved.relocatedTyping("Console")) return fail("Relocated console lost input focus");
        const std::vector<TextInput::Input> command{{.text = "echo preserved"}, {.key = {.scancode = Key::Enter}}};
        ui.begin(nullptr);
        moved.begin(false, false);
        moved.events(command, nullptr, false);
        if (!moved.takeCommand().empty()) return fail("Original panel consumed relocated console input");
        moved.drawRelocated("Console", area, nullptr, command, false);
        if (moved.takeCommand() != "echo preserved" || !moved.takeCommand().empty())
            return fail("Relocated console did not submit exactly once");
        moved.drawRelocated("Console", area, nullptr, {{.text = "echo draft"}}, false);
        moved.relocated("Console", false);
        if (!moved.activate("Console")) return fail("Could not reattach console");
        auto returned = frame();
        moved.prepare(returned);
        if (auto status = refresh(returned); !status) return status;
        if (!returned.pane("Console").w || !returned.drawing.dockTitles.contains("Console"))
            return fail("Returning the console did not restore its tab");
        moved.events({{.key = {.scancode = Key::Enter}}}, nullptr, false);
        if (moved.takeCommand() != "echo draft") return fail("Docking lost the console command draft");

        moved.relocated("Output", true);
        click(area.x + 14, area.y + 12);
        moved.drawRelocated("Output", area, nullptr, {}, false);
        if (moved.filtering() || !moved.relocatedTyping("Output"))
            return fail("Relocated output filter was routed to the original panel");
        moved.relocated("Terminal", true);
        auto toggle = frame();
        toggle.terminalToggle = true;
        ui.begin(nullptr);
        moved.prepare(toggle);
        if (auto status = refresh(toggle); !status) return status;
        if (toggle.terminalToggle || toggle.pane("Terminal").w || toggle.drawing.dockTitles.contains("Terminal"))
            return fail("Shortcut reopened a relocated terminal in its original panel");
    }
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
    for (std::string_view view : {"Timeline", "Memory", "Build", "World", "Live", "Network"}) {
        ui.begin(nullptr);
        panel.restore(view, false);
        if (panel.view() != view) return fail("Missing profiler view");
        panel.draw(ui, {0, 0, 270, 240});
        if (auto status = ui.finish(); !status) return status;
    }
    for (int x : {634, 14}) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=32, .pressed=true, .inside=true};
        panel.draw(ui, {0, 0, 720, 240});
        ui.mouse = {};
        if (auto status = ui.finish(); !status) return status;
        auto capture = panel.frame(runtime);
        const auto link = runtime.networkSimulation;
        const bool impaired = x>100;
        if (link.lagMs!=(impaired?180:0) || link.jitterMs!=(impaired?80:0) || link.lossPercent!=(impaired?10:0))
            return fail("Network presets should apply before Play without recording");
    }
    for (int width : {270, 720}) {
        ui.begin(nullptr);
        ui.mouse = {.x=14, .y=10, .pressed=true, .inside=true};
        panel.draw(ui, {0, 0, width, 240});
        ui.mouse = {};
        if (auto status = ui.finish(); !status) return status;
        if (!panel.recording()) return fail("Network profile recording did not start");
        {
            auto capture = panel.frame(runtime);
            Alpha::Engine::FrameProfiler::network(runtime, {.sentBytes=2048, .peers=1, .rttMs=12, .rttSamples=1});
        }
        ui.begin(nullptr);
        panel.draw(ui, {0, 0, width, 240});
        if (auto status = ui.finish(); !status) return status;
        ui.begin(nullptr);
        ui.mouse = {.x=14, .y=10, .pressed=true, .inside=true};
        panel.draw(ui, {0, 0, width, 240});
        ui.mouse = {};
        if (auto status = ui.finish(); !status) return status;
    }
    panel.restore("Timeline", false);
    for (int width : {270, 720}) {
        ui.begin(nullptr);
        ui.mouse = {};
        panel.draw(ui, {0, 0, width, 240});
        if (auto status = ui.finish(); !status) return status;
    }
    // Acquire a snapshot, then click a bar in the wide timeline to freeze the capture.
    for (int y : {10, 54}) {
        ui.begin(nullptr);
        ui.mouse = {.x=14, .y=float(y), .pressed=true, .inside=true};
        panel.draw(ui, {0, 0, 720, 240});
        ui.mouse = {};
        if (auto status = ui.finish(); !status) return status;
        if (panel.recording() != (y == 10)) return fail("Timeline inspection did not pause recording");
        auto capture = panel.frame(runtime);
        auto zone = FrameProfiler::zone(runtime, "Tests", "Inspect");
    }
    panel.restore("Compare", false);
    if (panel.view() != "Compare") return fail("Missing profile comparison");
    for (int x : {10, 136, 265, 330, 389, 480, 525}) {
        click(x, 33);
        panel.draw(ui, {0, 0, 720, 240});
        if (auto status = ui.finish(); !status) return status;
    }
    ui.begin(nullptr);
    panel.draw(ui, {0, 0, 270, 240});
    if (auto status = ui.finish(); !status) return status;
    ui.begin(nullptr);
    return {};
}
}
