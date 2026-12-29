#pragma once

#include "DockDrag.hpp"

namespace Editor {
inline Status checkDockDrag(Surface& ui) {
    using Site = DockSite;
    DockDrag drag;
    ui.begin(nullptr);
    const int height = ui.height;
    auto frame = [&](PointerState mouse, bool blocked = false, bool right = false, bool overlay = false) {
        ui.begin(nullptr);
        ui.mouse = mouse;
        if (right) ui.gestures.pressed = RightButton;
        drag.beginFrame(ui, blocked, nullptr);
        // The workspace reserves its strip and masks the pointer for panel drawing.
        ui.height -= 30;
        ui.mouse = {};
        drag.target(Site::Workspace, overlay ? Box{0, 0, ui.width, height} : Box{0, ui.height, ui.width, 30});
        drag.target(Site::Hierarchy, {0, 40, 190, 340});
        drag.target(Site::Scene, {200, 40, 210, 340});
        drag.target(Site::Inspector, {420, 40, 360, 340});
        if (!overlay) {
            drag.tab(Site::Hierarchy, "tool:12", {28, 74, 94, 24}, "Assets");
            drag.tab(Site::Inspector, "", {424, 46, 72, 24});
            // Registration order and a temporary ID must not affect insertion.
            drag.tab(Site::Inspector, "second", {600, 46, 100, 24});
            drag.tab(Site::Inspector, std::string("first"), {500, 46, 100, 24});
        }
        auto result = drag.finish(ui);
        ui.height = height;
        return result;
    };
    auto down = [] { return PointerState{.x=50, .y=80, .down=true, .pressed=true, .inside=true}; };
    auto up = [](float x, float y) { return PointerState{.x=x, .y=y, .released=true, .inside=true}; };
    auto quick = [](float x, float y) {
        return PointerState{.x=4, .y=1, .pressed=true, .released=true, .inside=true,
                            .pressX=50, .pressY=80, .releaseX=x, .releaseY=y,
                            .hasEdgePositions=true, .pressInside=true, .releaseInside=x>=0 && y>=0};
    };
    if (frame(down()) || !drag.pressed() || drag.dragging() ||
        frame({.x=55, .y=83, .down=true, .inside=true}) || drag.dragging() ||
        frame(up(55, 82)) || drag.pressed() || frame(quick(80, 85)))
        return fail("Click, jitter or self-drop moved a dock tab");
    auto before = frame(quick(512, 53));
    auto after = frame(quick(583, 53));
    auto append = frame(quick(685, 53));
    if (!before || before->site != Site::Inspector || before->id != "tool:12" || before->before != "first" ||
        before->detach || !after || after->before != "second" || !append || !append->before.empty() ||
        append->detach || drag.pressed() || frame(up(685, 53)))
        return fail("Fast dock drag lost a release edge or inserted at the wrong slot");
    auto native = quick(260, 195);
    native.pressX = 460;
    native.pressY = 55;
    if (frame(native) || drag.pressed()) return fail("A fixed pane title became draggable");
    native.pressInside = false;
    native.pressX = 50;
    native.pressY = 80;
    if (frame(native)) return fail("An outside press captured a dock title");
    if (frame(down()) || frame({.x=306, .y=248, .down=true, .inside=true}, false, false, true) ||
        !drag.dragging() || !ui.finish())
        return fail("Missing drag feedback over a maximized document");
    auto pane = frame(up(310, 206), false, false, true);
    if (!pane || pane->site != Site::Scene || pane->id != "tool:12" || pane->detach || !pane->before.empty())
        return fail("A temporary docking overlay lost the dragged document");
    auto strip = frame(quick(350, float(height - 8)));
    auto outside = frame(quick(-40, 81));
    if (!strip || strip->site != Site::Workspace || strip->detach ||
        !outside || !outside->detach || outside->site != Site::Hierarchy || outside->id != "tool:12" ||
        frame(quick(10, 10)))
        return fail("Workspace strip, empty space and outside detach were confused");
    for (int mode = 0; mode < 4; ++mode) {
        frame(down());
        frame({.x=340, .y=80, .down=true, .inside=true});
        if (mode == 0) drag.cancel();
        const auto dropped = mode == 1 ? frame({}) : frame(up(340, 80), mode == 2, mode == 3);
        if (dropped || drag.dragging() || drag.pressed() || frame(up(340, 80)))
            return fail("Cancelled drag survived capture loss, modal input or a right click");
    }
    auto scaled = quick(640, 67);
    scaled.pressX = 62.5f;
    scaled.pressY = 100;
    DisplayScale zoom;
    zoom.fit(1700, 1000, 125);
    zoom.logical(scaled);
    auto logical = frame(scaled);
    if (!logical || logical->site != Site::Inspector || logical->before != "first")
        return fail("Scaled drag coordinates were converted twice");
    ui.begin(nullptr);
    return {};
}
} // namespace Editor
