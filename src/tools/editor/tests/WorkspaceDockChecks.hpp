#pragma once

#include "WorkspaceDock.hpp"

namespace Editor {
inline Status checkWorkspaceDock(Surface& ui, Runtime& runtime, const std::filesystem::path& root) {
    using enum DockSite;
    DockGroups groups;
    groups.move("Console", Inspector);
    groups.move("Output", Inspector, "Console");
    groups.move("Terminal", Inspector, "Console");
    if (groups.at(Inspector).tabs != std::vector<std::string>{"Output","Terminal","Console"} ||
        groups.at(Inspector).selected != "Terminal") return fail("Wrong insertion point in dock group");
    groups.move("Terminal", Inspector, "Output");
    groups.move("Terminal", Project);
    if (groups.at(Inspector).tabs != std::vector<std::string>{"Output","Console"} ||
        groups.at(Inspector).selected != "Output" || groups.at(Project).selected != "Terminal")
        return fail("Moving a tab lost another tab or the adjacent selection");
    groups.move("Terminal", Bottom);
    groups.move("tool:1", Scene);
    groups.move("tool:2", Scene);
    groups.prune([](auto id) { return id == "tool:1"; });
    if (groups.owner("Terminal") != Bottom || !groups.at(Project).tabs.empty() ||
        groups.at(Scene).selected != "tool:1" || groups.owner("tool:2") != Workspace)
        return fail("Closing or returning a tab left a stale dock entry");

    Output logs;
    ConsoleDock console(ui, logs, root, root / "test.dock");
    StudioTabs tools;
    WorkspaceDock dock(console, tools);
    TextInput input;
    auto draw = [&](int x, int y, int phase, bool blocked = false) -> Status {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .down=phase == 1 || phase == 2, .pressed=phase == 1,
                    .released=phase == 3, .inside=true};
        if (phase == 1) ui.gestures.pressed = LeftButton;
        dock.begin(ui, nullptr, blocked);
        Window* window{};
        dock.route(ui, window);
        dock.layout({0,40,250,500},{0,540,250,180},{250,40,740,500},{990,40,300,680},{250,540,740,180});
        if (!console.relocated("Console")) dock.drag().tab(Bottom, "Console", {250,540,82,24});
        if (!console.relocated("Output")) dock.drag().tab(Bottom, "Output", {335,540,82,24});
        if (auto s = dock.draw(ui, runtime, input, 0, blocked); !s) return s;
        return dock.finish(ui, runtime);
    };
    auto drag = [&](int x, int y, int toX, int toY) {
        return draw(x,y,1) && draw(toX,toY,2) && draw(toX,toY,3);
    };
    if (!drag(272,551,1100,330) || !console.relocated("Console") || dock.showing(Inspector) ||
        dock.native(Inspector).w != 0) return fail("Console was not moved into the inspector");
    if (!draw(1020,51,1) || !draw(1020,51,3) || !dock.showing(Inspector) || dock.native(Inspector).y <= 40)
        return fail("The inspector tab could not be selected beside the console");
    if (!drag(1120,51,100,90) || dock.showing(Hierarchy) || !dock.showing(Inspector) ||
        dock.native(Inspector).y != 40) return fail("The relocated tab could not move between panes");
    if (!draw(120,51,1) || !draw(500,320,2,true) || !draw(500,320,3) || dock.showing(Hierarchy))
        return fail("Modal input did not cancel a dock gesture");
    if (!drag(120,51,405,580) || console.relocated("Console") || !dock.showing(Hierarchy))
        return fail("Dropping into the original dock did not return the console");
    ui.begin(nullptr);
    return {};
}
}
