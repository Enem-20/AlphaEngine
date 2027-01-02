#pragma once

#include "WorkspaceMenu.hpp"
#include "WorkspaceInput.hpp"
#include "WorkspaceCommands.hpp"
#include "EditorFrame.hpp"

namespace Editor {
inline Status checkWorkspaceMenu(Surface& ui) {
    static_assert(WorkspaceCommands::edit("UndoScene") == EditorCommand::Undo);
    static_assert(WorkspaceCommands::edit("RedoScene") == EditorCommand::Redo);
    static_assert(WorkspaceCommands::edit("Save") == EditorCommand::SaveAll);
    static_assert(WorkspaceCommands::edit("BuildAllReleases") == EditorCommand::BuildAllReleases);
    static_assert(WorkspaceCommands::create("NewUI") == Creator::Screen);
    static_assert(WorkspaceCommands::create("NewDialogue") == Creator::Graph);
    static_assert(!WorkspaceCommands::create("New"));
    static_assert(WorkspaceFocus{.field=true}.captured() && !WorkspaceFocus{.field=true}.modal(false,false));
    static_assert(WorkspaceFocus{.context=true}.modal(false,false));
    ui.begin(nullptr);
    ui.mouse = {.x=91,.y=62,.pressed=true,.inside=true};
    ui.gestures.rows = 2;
    auto pointer = WorkspacePointer::take(ui);
    if (ui.mouse.pressed || ui.gestures.rows) return fail("Dialog forwarded input to the workspace");
    pointer.restore(ui, false);
    if (ui.mouse.pressed || ui.mouse.x!=91) return fail("Popup consumed its opening click");
    std::move(pointer).restore(ui);
    if (!ui.mouse.pressed || ui.gestures.rows!=2) return fail("Dialog lost a click or wheel input");
    WorkspaceMenu menu;
    constexpr Box bar{10, 5, 224, 26};
    auto click = [&](int x, int y, WorkspaceMenu::State state = {}, int space = 0) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .inside = true};
        menu.beginFrame();
        menu.bar(ui, bar, space);
        return menu.draw(ui, nullptr, state);
    };
    EditorFrame::Drawing layout;
    layout.panes.emplace("MenuBar", bar);
    layout.items.push_back({"Fill", {0, 0, 800, 38}});
    layout.items.push_back({"Button", {446, 5, 60, 26}, "Play"});
    layout.items.push_back({"Button", {240, 42, 60, 26}, "Other"});
    const int space = layout.spaceAfterMenu(bar, 800);
    if (space != 212 || click(310, 16, {}, space) != "BuildAllReleases" || menu.active())
        return fail("Release toolbar button did not start a one-click build");
    for (auto state : {WorkspaceMenu::State{.building=true}, WorkspaceMenu::State{.playing=true},
                       WorkspaceMenu::State{.releaseBlocked=true}})
        if (!click(310, 16, state, space).empty()) return fail("Release toolbar button enabled while busy");
    EditorFrame::Drawing narrow;
    narrow.panes.emplace("CodeNavigation", Box{270, 5, 56, 26});
    if (!click(310, 16, {}, narrow.spaceAfterMenu(bar, 800)).empty())
        return fail("Release toolbar button overlaps a custom pane");
    if (!click(140, 10).empty() || !menu.active() || click(152, 68) != "BuildGame" || menu.active())
        return fail("Standalone game command unavailable in Build menu");
    click(140, 10);
    if (!click(152, 68, {.playing=true}).empty() || menu.active())
        return fail("Build Game available in Play");
    int y = 88;
    for (auto key : {"BuildAllReleases", "ReleaseSettings", "Clean", "Rebuild", "ResetCMake", "Platforms", "TestRunner"}) {
        click(140, 10);
        if (click(152, y) != key) return fail("Missing Build menu command");
        for (auto state : {WorkspaceMenu::State{.building=true}, WorkspaceMenu::State{.playing=true}}) {
            click(140, 10);
            if (!click(152, y, state).empty()) return fail("Build action enabled during build or Play");
        }
        y += 22;
    }
    click(15, 10);
    if (WorkspaceCommands::edit(click(20, 68)) != EditorCommand::FindFile)
        return fail("File menu cannot open file search");
    click(65, 10);
    if (WorkspaceCommands::edit(click(75, 88)) != EditorCommand::FindText)
        return fail("Edit menu cannot open project text search");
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
    for (auto key : {"ShaderStudio", "AnimationStudio", "EffectStudio", "BehaviorStudio", "WorldStudio", "TerrainStudio", "AudioStudio", "InputActionsStudio", "DataStudio", "VersionStudio", "LiveReload"}) {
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
