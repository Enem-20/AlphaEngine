#pragma once

#include "WorkspaceMenu.hpp"

namespace Editor {
inline Status checkWorkspaceMenu(Surface& ui) {
    WorkspaceMenu menu;
    auto click = [&](int x, int y, WorkspaceMenu::State state = {}) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .inside = true};
        menu.beginFrame();
        menu.bar(ui, {10, 5, 224, 26});
        return menu.draw(ui, nullptr, state);
    };
    if (!click(140, 10).empty() || !menu.active() || click(152, 68) != "BuildGame" || menu.active())
        return fail("Standalone game command unavailable in Build menu");
    click(140, 10);
    if (!click(152, 68, {.playing=true}).empty() || menu.active())
        return fail("Build Game available in Play");
    int y = 88;
    for (auto key : {"Clean", "Rebuild", "ResetCMake"}) {
        click(140, 10);
        if (click(152, y) != key) return fail("Missing Build menu command");
        for (auto state : {WorkspaceMenu::State{.building=true}, WorkspaceMenu::State{.playing=true}}) {
            click(140, 10);
            if (!click(152, y, state).empty()) return fail("Build action enabled during build or Play");
        }
        y += 22;
    }
    click(15, 10);
    if (click(20, 42, {.playing=true, .hasFile=true}) != "Save")
        return fail("Cannot save Play sources from File");
    click(15, 10);
    if (click(20, 88, {.playing=true, .hasFile=true}) != "CloseFile")
        return fail("Cannot return to Play from File");
    click(15, 10);
    click(166, 10);
    if (click(210, 42) != "Profiler") return fail("Cannot switch from File to View / Profiler");
    click(166, 10);
    if (click(210, 152, {.playing=true}) != "SimulationDebugger")
        return fail("Cannot open Simulation Debugger during Play");
    y = 42;
    for (auto key : {"ShaderStudio", "AnimationStudio", "EffectStudio", "BehaviorStudio", "WorldStudio", "TerrainStudio", "AudioStudio", "VersionStudio", "LiveReload"}) {
        click(212, 10);
        if (click(216, y) != key) return fail("Cannot navigate Tools menu to " + std::string(key));
        y += 22;
    }
    click(15, 10);
    if (!click(590, 15).empty() || menu.active()) return fail("Cannot dismiss menu");
    ui.begin(nullptr);
    return {};
}
}
