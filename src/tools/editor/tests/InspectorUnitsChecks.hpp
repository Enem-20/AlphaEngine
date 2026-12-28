#pragma once

#include "InspectorUnits.hpp"

namespace Editor {
inline Status checkInspectorUnits(Surface& ui) {
    Document doc("units.json");
    auto& edit = doc.edit;
    edit.scene().unitAlias = "cm";
    edit.scene().unitScale = 2.5;
    edit.scene().append({"First", "Cube", 0, 0, 100, 100, "#ffffff"});
    edit.scene().append({"Second", "Cube", 0, 0, 100, 100, "#ffffff"});
    edit.data.scenes.push_back(edit.scene());
    edit.data.scenes.back().name = "Other";
    edit.select({0}, 0);
    InspectorUnits units;
    const Box box{120, 120, 65, 24};
    auto show = [&](bool press, bool enabled = true) {
        ui.begin(nullptr);
        units.beginFrame();
        ui.mouse = {.x=130, .y=132, .pressed=press, .inside=true};
        units.button(ui, box, doc, enabled);
        ui.mouse.pressed = false;
        units.draw(ui, doc, nullptr);
        return units.active();
    };
    auto choose = [&](int row) {
        if (!show(true)) return false;
        units.beginFrame();
        units.button(ui, box, doc, true);
        ui.mouse.y = float(box.y + box.h + 12 + row * 24);
        ui.mouse.pressed = true;
        units.draw(ui, doc, nullptr);
        return !units.active();
    };
    if (show(true, false) || !choose(3) || doc.dirty || edit.scene().unitAlias != "cm")
        return fail("Inspector changed custom units without an edit");
    if (!choose(1) || edit.scene().unitAlias != "m" || !doc.dirty)
        return fail("Inspector did not select metres");
    doc.undo();
    if (edit.scene().unitAlias != "cm") return fail("Unit undo lost the original label");
    doc.undo(true);
    if (edit.scene().unitAlias != "m" || !choose(2) || edit.scene().unitAlias != "ft" ||
        !choose(0) || !edit.scene().unitAlias.empty() || edit.scene().unitScale != 2.5)
        return fail("Choosing units changed the scale or skipped a label");
    const auto revision = doc.revision();
    if (!show(true) || show(false, false)) return fail("Disabled unit menu stayed open");
    if (!show(true)) return fail("Cannot reopen unit menu");
    edit.select({1}, 1);
    if (show(false)) return fail("Unit menu followed selection");
    if (!show(true)) return fail("Cannot open unit menu on second object");
    edit.page = 1;
    if (show(false)) return fail("Unit menu followed scene switch");
    if (!show(true)) return fail("Cannot open unit menu on second scene");
    units.beginFrame();
    units.draw(ui, doc, nullptr);
    if (units.active() || doc.revision() != revision) return fail("Missing inspector left a unit edit active");
    return {};
}
}
