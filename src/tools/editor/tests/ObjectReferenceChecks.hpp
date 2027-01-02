#pragma once

#include "ComponentInspector.hpp"
#include "InspectorEdit.hpp"
#include "ObjectTree.hpp"
#include "SceneEdits.hpp"

namespace Editor {
inline Status checkObjectReferences(Surface& ui, const std::filesystem::path& dir) {
    static_assert(ComponentGroups::of("SplitScreen") == ComponentGroups::Cameras);
    PlayApi api{};
    api.describe = [](std::vector<ComponentSource>& out) {
        auto& source = out.emplace_back();
        source.value = {"Links", {{"target", 0}, {"options.other", 0}, {"number", 9021}, {"options.focus", 0}}};
        source.objectReferences = {"target", "options.other", "options.focus"};
        source.componentReferences = {{"options.focus", "Beacon"}};
        out.emplace_back().value.type = "Beacon";
    };
    api.current = [](GameObject*, const auto&, const auto& field) { return field.value; };
    api.allow = [](const auto&, const auto&) { return true; };
    Document doc(dir / "scenes.json");
    doc.catalog = &api;
    auto& edit = doc.edit;
    auto append = [&](std::string name, int id) {
        edit.scene().append({std::move(name), "Rectangle", 0, 0, 10, 10, "#ffffff"});
        edit.scene().objects.back().id = id;
    };
    append("Owner", 21);
    append("North", 9021);
    append("South", 523);
    append("Hidden", 24);
    edit.select({0}, 0);
    ComponentInspector panel;
    panel.refresh(api, doc);
    edit.object()->components.push_back(panel.find("Links")->value);
    for (int i : {0, 1, 3}) edit.scene().objects[i].components.push_back(panel.find("Beacon")->value);
    ObjectTree tree;
    SceneEdits edits{doc};
    std::string focus, draft;
    bool failed{}, liveTree{};
    int numbers{};
    auto frame = [&](PointerState mouse, std::span<const TextInput::Input> events = {}) {
        ui.begin(nullptr);
        ui.mouse = mouse;
        const bool choosing = panel.referenceOpen();
        if (choosing) ui.mouse = {};
        panel.beginChoices(24);
        const int dragged = tree.draw(ui, 240, 400, doc, !liveTree,
            [&](int i, bool, bool, const std::vector<int>&) { edit.select({i}, i); }, [](int, int) {},
            [&](const auto& items, int parent) { if (!edits.reparent(items, parent)) failed = true; },
            -1, 24, false, panel.hasObjectReferences(*edit.object()));
        panel.dragObject(dragged);
        numbers = 0;
        panel.draw(ui, doc, {300, 360, 0}, nullptr, focus, draft, [](auto&&...) {},
                   [&](auto&&...) { ++numbers; }, [](Box, auto, auto) { return false; });
        ui.mouse = mouse;
        if (!choosing) ui.mouse.pressed = false;
        panel.drawChoices(ui, doc, nullptr, [&](auto field, double id) {
            if (!InspectorEdit::apply(doc, std::move(field), id)) failed = true;
        }, events);
    };
    auto click = [&](float x, float y) { frame({.x=x, .y=y, .pressed=true, .inside=true}); };
    auto value = [&](int i) { return edit.scene().objects.front().components.front().fields[i].value; };
    char buffer[48];
    auto label = [&](double id) { return ObjectReferencePicker::label(doc, id, 24, buffer); };
    if (label(0) != "None" || label(9021) != "North" || label(24) != "Missing #24" ||
        label(4294967295.) != "Missing #4294967295") return fail("Object reference labels");
    auto accepts = ObjectReferencePicker::accepts;
    auto builtIn = *edit.object();
    if (!accepts(builtIn, "Transform") || !accepts(builtIn, "Rectangle") ||
        accepts(builtIn, "Material") || accepts(builtIn, "Unregistered") || accepts(builtIn, "Camera3D"))
        return fail("Built-in component filter");
    builtIn.material = "materials/test.mat";
    builtIn.selectRenderer("MeshRenderer");
    builtIn.components.emplace_back().type = "Primitive3D";
    if (!accepts(builtIn, "Material") || !accepts(builtIn, "MeshRenderer") ||
        !accepts(builtIn, "Primitive3D") || accepts(builtIn, "Rectangle"))
        return fail("Secondary renderer component filter");
    builtIn.parts.legacyCamera = true;
    if (!accepts(builtIn, "Camera3D")) return fail("Legacy camera component filter");

    const PointerState press{.x=66, .y=128, .down=true, .pressed=true, .inside=true};
    liveTree = true;
    frame(press);
    frame({.x=66, .y=106, .released=true, .inside=true});
    if (edit.index != 0 || edit.scene().objects[1].parent) return fail("Play allowed reparenting");
    frame(press);
    frame({.x=480, .y=76, .released=true, .inside=true});
    if (edit.index != 0 || value(0) != 9021) return fail("Play hierarchy did not supply the reference");
    doc.undo();
    liveTree = false;
    frame(press);
    frame({.x=480, .y=76, .down=true, .inside=true});
    if (numbers != 1 || edit.index != 0 || value(0)) return fail("Drag replaced the reference owner");
    frame({.x=480, .y=76, .released=true, .inside=true});
    if (failed || edit.index != 0 || value(0) != 9021 || value(1) || panel.choicesOpen())
        return fail("Hierarchy did not assign a scene ID to the reference");
    doc.undo();
    if (value(0)) return fail("Object reference undo");
    doc.undo(true);
    if (value(0) != 9021) return fail("Object reference redo");
    click(648, 76);
    if (value(0)) return fail("Clear object reference");

    click(480, 106);
    if (!panel.referenceOpen()) return fail("Missing object picker for a nested field");
    const TextInput::Input byName[]{{{}, "oUtH"}, {{Key::Enter}, {}}};
    frame({}, byName);
    if (value(0) || value(1) != 523 || panel.choicesOpen()) return fail("Object search by name");
    click(480, 76);
    const TextInput::Input hidden[]{{{}, "#24"}, {{Key::Enter}, {}}};
    frame({}, hidden);
    if (!panel.referenceOpen() || value(0)) return fail("Picked a hidden object");
    const TextInput::Input escape[]{{{Key::Escape}, {}}};
    frame({}, escape);
    if (panel.choicesOpen() || value(0)) return fail("Object picker escape");
    click(480, 76);
    const TextInput::Input byId[]{{{}, "#9021"}, {{Key::Enter}, {}}};
    frame({}, byId);
    if (failed || value(0) != 9021 || value(1) != 523) return fail("Object search by ID");

    constexpr float focusY = 166;
    auto drag = [&](float fromX, float fromY, float toY) {
        frame({.x=fromX, .y=fromY, .down=true, .pressed=true, .inside=true});
        frame({.x=480, .y=toY, .released=true, .inside=true});
    };
    drag(340, 226, focusY); // Beacon header on the owner.
    if (value(3) != 21) return fail("Drop a component header on a typed reference");
    const auto before = doc.revision();
    drag(66, 150, focusY); // South has no Beacon.
    drag(480, 106, focusY); // Reference to South.
    if (doc.revision() != before || value(3) != 21 || panel.choicesOpen())
        return fail("Incompatible component drop changed a field or history");
    click(480, focusY);
    frame({}, byName);
    if (!panel.referenceOpen() || value(3) != 21) return fail("Component filter bypassed by name");
    frame({}, escape);
    click(480, focusY);
    const TextInput::Input wrongType[]{{{}, "#523"}, {{Key::Enter}, {}}};
    frame({}, wrongType);
    if (!panel.referenceOpen() || value(3) != 21) return fail("Component filter bypassed by ID");
    frame({}, escape);
    click(480, focusY);
    frame({}, hidden);
    if (!panel.referenceOpen() || value(3) != 21) return fail("Hidden component offered by ID");
    frame({}, escape);
    drag(66, 128, focusY);
    if (value(3) != 9021 || edit.index != 0) return fail("Drop an object containing the requested component");
    const auto revision = doc.revision();
    drag(340, 46, focusY); // Links and Beacon exist on the same owner.
    if (value(3) != 9021 || doc.revision() != revision) return fail("Wrong component header changed the target");
    click(648, focusY);
    if (value(3)) return fail("Clear component reference");
    drag(480, 76, focusY);
    if (value(3) != 9021 || value(0) != 9021) return fail("Copy an object reference onto a component field");
    drag(480, focusY, 106);
    if (value(1) != 9021 || value(3) != 9021) return fail("Copy a component reference to an earlier row");
    doc.undo();
    if (value(1) != 523) return fail("Undo component reference copy");
    frame({.x=480, .y=focusY, .down=true, .pressed=true, .inside=true});
    frame({.x=480, .y=focusY, .released=true, .inside=true});
    if (!panel.referenceOpen()) return fail("Ordinary click on a draggable reference");
    frame({}, escape);
    click(648, focusY);
    click(480, focusY);
    frame({}, byId);
    if (failed || value(3) != 9021) return fail("Pick matching component by ID");
    doc.store("Detach Beacon");
    edit.scene().objects[1].components.clear();
    if (ObjectReferencePicker::label(doc, value(3), 24, buffer, "Beacon") != "Missing #9021" ||
        label(value(0)) != "North") return fail("Missing component changed an object reference");
    doc.undo();
    if (ObjectReferencePicker::label(doc, value(3), 24, buffer, "Beacon") != "North")
        return fail("Undo component removal did not restore a reference");
    click(480, 76);
    click(480, 134); // None, first row below the search box.
    if (value(0) || panel.choicesOpen()) return fail("Object picker None");
    doc.undo();
    click(480, 76);
    doc.store("Rename target");
    edit.scene().objects[1].name = "Renamed";
    frame({}, byName);
    if (panel.choicesOpen() || value(0) != 9021 || label(value(0)) != "Renamed")
        return fail("Stale object picker after rename");

    frame(press);
    frame({.x=66, .y=106, .released=true, .inside=true});
    if (failed || edit.index != 1 || edit.scene().objects[1].parent != 21)
        return fail("Reference drag broke reparenting");
    edit.select({0}, 0);
    frame(press);
    frame({.x=66, .y=128, .released=true, .inside=true});
    if (edit.index != 1) return fail("Reference drag broke normal selection");

    edit.select({0}, 0);
    auto copy = edits.duplicate(nullptr, panel.sources());
    if (!copy || *copy != 4 || edit.scene().objects.size() != 6) return fail("Duplicate linked branch");
    auto copiedValue = [&](int i) { return edit.scene().objects[4].components.front().fields[i].value; };
    if (copiedValue(0) != edit.scene().objects[5].id || copiedValue(1) != 523 || copiedValue(2) != 9021 ||
        copiedValue(3) != edit.scene().objects[5].id ||
        value(0) != 9021) return fail("Internal, external or numeric field changed on branch copy");
    doc.undo();
    edit.select({0, 2}, 0);
    if (!edits.duplicate(nullptr, panel.sources()) || edit.scene().objects.size() != 7 ||
        copiedValue(0) != edit.scene().objects[5].id || copiedValue(1) != edit.scene().objects[6].id)
        return fail("Cross-branch object reference copy");

    edit.select({1}, 1);
    if (doc.objectIndex(9021) != 1 || label(9021) != "Renamed") return fail("Object index after copy");
    std::swap(edit.scene().objects[1], edit.scene().objects[2]);
    if (doc.objectIndex(9021) != 2 || edit.selection() != std::vector<int>{2})
        return fail("Cached selection or reference followed the old slot");
    std::swap(edit.scene().objects[1], edit.scene().objects[2]);
    edit.select({0}, 0);
    doc.store("Remove target");
    edit.scene().erase(1);
    if (label(value(0)) != "Missing #9021") return fail("Deleted object still resolved");
    doc.undo();
    if (label(value(0)) != "Renamed") return fail("Missing reference after undo");
    auto other = edit.scene();
    other.name = "Other scene";
    other.objects[1].id = 100;
    edit.data.scenes.push_back(std::move(other));
    edit.page = 1;
    if (doc.objectIndex(9021) >= 0) return fail("Reference resolved across scenes");
    edit.page = 0;
    if (doc.objectIndex(9021) != 1) return fail("Stale missing reference after changing scene");
    return {};
}
}
