#pragma once

#include "PlayEdits.hpp"
#include <Alpha/Engine/Material.hpp>

namespace Editor {
inline Status checkPlayHistory(Document& doc, GameObject* live, GameObject* replacement, RenderLayer& layer) {
    auto& state = doc.edit;
    const auto box = state.index;
    auto find = [&](unsigned i) -> GameObject* { return i == unsigned(box) ? live : nullptr; };
    PlayEdits edits;
    auto undo = [&] { return edits.undo(doc, find); };
    auto redo = [&] { return edits.undo(doc, find, true); };
    const auto name = InspectorField::component("RenderLayer", "name");
    const auto visible = InspectorField::component("RenderLayer", "visible");
    const auto x = InspectorField::positionX();
    layer.name = "simulated";
    if (auto s = edits.write(doc, live, name, "debug"); !s) return s;
    state.index = 0; // History targets the edited object, not the current selection.
    if (!undo() || layer.name != "simulated" || edits.pending() || edits.canUndo() || !edits.canRedo())
        return fail("Play Undo did not restore the original live text");
    if (!redo() || layer.name != "debug" || state.index != 0 || !edits.pending() || edits.canRedo())
        return fail("Play Redo required the original selection");
    state.index = box;
    if (!edits.write(doc, live, visible, 0) || layer.visible || !undo() || !layer.visible)
        return fail("Play Undo did not restore the component flag");
    if (edits.write(doc, live, visible, 2) || !edits.canRedo())
        return fail("Rejected live edit discarded Redo");
    auto& pose = live->transform();
    state.object()->rz = 270;
    const auto authored = state.object()->placement().transform();
    pose.position.x = 1.23456f;
    if (!edits.write(doc, live, x, "3.5") || edits.canRedo())
        return fail("A new edit kept a stale Redo branch");
    if (edits.undo(doc, [&](unsigned) -> GameObject* { return nullptr; }) ||
        edits.undo(doc, [&](unsigned) { return replacement; }) || pose.position.x != 1.75f ||
        edits.changes().size() != 2)
        return fail("Play Undo followed a disappeared or replaced object");
    auto originalScene = std::exchange(state.scene().name, "Another scene");
    if (undo()) return fail("Play Undo crossed scene boundaries");
    state.scene().name = std::move(originalScene);
    pose.position.y = 11.5f;
    if (!undo() || pose.position.x != 1.23456f || pose.position.y != 11.5f || !redo())
        return fail("Play Undo rounded a transform or rewound the simulation");
    const auto start = pose;
    pose.position.x = 3.456f;
    pose.position.z = -1.23f;
    pose.rotation.z = 45;
    if (!edits.capturePose(doc, live, &start) || edits.changes().size() != 4)
        return fail("Play gizmo captured an untouched axis");
    const auto dragged = pose;
    pose = authored;
    if (!edits.capturePose(doc, live, &dragged) || edits.changes().size() != 1 ||
        !undo() || edits.changes().size() != 4 || pose.position.x != 3.456f || pose.position.z != -1.23f ||
        !redo() || edits.changes().size() != 1 || pose.position.x != authored.position.x || pose.rotation.z != 270)
        return fail("Reset Pose did not restore the previous Stop proposals on Undo");
    if (!undo() || !undo() || edits.changes().size() != 2 || pose.position.x != start.position.x ||
        pose.position.z != start.position.z || std::get<int>(edits.changes().back().after) != 175)
        return fail("Play gizmo did not undo as one operation");
    if (!edits.setActive(doc, live, false) || live->active() || !undo() || !live->active() ||
        !redo() || live->active() || edits.changes().size() != 2)
        return fail("Play activity was not reversible or queued an authored change");
    live->setActive(true);
    edits.clearHistory();
    if (edits.canUndo() || edits.canRedo() || !edits.pending() || doc.dirty || state.object()->x != 10)
        return fail("Clearing Play history changed Stop proposals or the document");
    edits.discard();
    state.object()->rz = 0;
    layer.name = "default";
    pose = authored;
    return {};
}

inline Status checkPlayEdits(const PlayApi& api) {
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    auto created = runtime->createObject("Box");
    if (!created) return fail(created.error());
    auto* live = *created;
    auto layer = live->addComponent<RenderLayer>();
    if (!layer) return fail(layer.error());
    Document doc({});
    doc.catalog = &api;
    auto& state = doc.edit;
    state.scene().unitScale = 2;
    state.scene().append({"Camera", "Camera", 0, 0, 60, 100, "#cccccc", 500});
    state.index = state.scene().append({"Box", "Cube", 10, 20, 200, 100, "#88bbee"});
    state.object()->components.push_back({"RenderLayer", {{"name", 0, "default"}, {"visible", 1}}});
    auto other = runtime->createObject("Replacement");
    if (!other) return fail(other.error());
    if (auto ok = checkPlayHistory(doc, live, *other, **layer); !ok) return ok;
    live->transform() = state.object()->placement().transform();
    live->transform().position.y = 9;
    const auto name = InspectorField::component("RenderLayer", "name");
    const auto visible = InspectorField::component("RenderLayer", "visible");
    const auto position = InspectorField::positionX();
    const auto scale = InspectorField::scaleX();
    PlayEdits edits;
    if (edits.write(doc, live, visible, 2) || edits.write(doc, live, position, "bad") ||
        edits.write(doc, live, scale, -1) || edits.write(doc, nullptr, name, "test") ||
        edits.write(doc, live, name, std::string("a\0b", 3)) || edits.pending())
        return fail("Invalid Play edit was accepted");
    if (auto status = edits.write(doc, live, visible, 0); !status) return status;
    if (auto status = edits.write(doc, live, name, "overlay"); !status) return status;
    if (auto status = edits.write(doc, live, position, "1.5"); !status) return status;
    if (auto status = edits.write(doc, live, position, "2.5"); !status) return status;
    if (auto status = edits.write(doc, live, scale, "1.75"); !status) return status;
    if ((*layer)->visible || (*layer)->name != "overlay" || live->transform().position.x != 1.25f ||
        live->transform().position.y != 9 || live->transform().scale.x != 3.5f ||
        edits.changes().size() != 4 || doc.dirty || state.object()->x != 10)
        return fail("Play edit lost the live target or wrote to the scene");
    edits.changes()[1].selected = false;
    live->transform().position.x = 15;
    (*layer)->visible = true;
    state.object()->scaleX = 2;
    if (edits.apply(doc) || doc.dirty || !edits.pending() || state.object()->x != 10)
        return fail("Conflicting Play edits partially applied");
    state.object()->scaleX = 1;
    if (auto status = edits.apply(doc); !status) return status;
    auto applied = [&] {
        const auto& object = *state.object();
        const auto& fields = object.components.front().fields;
        return object.x == 125 && object.y == 20 && object.scaleX == 1.75f &&
               fields[0].text == "default" && fields[1].value == 0;
    };
    if (!doc.dirty || edits.pending() || edits.canUndo() || !applied()) return fail("Play copied unselected or simulated values");
    doc.undo();
    if (state.object()->x != 10 || state.object()->scaleX != 1 || state.object()->components[0].fields[1].value != 1)
        return fail("Play changes were not a single Undo operation");
    doc.undo(true);
    if (!applied()) return fail("Cannot redo Play changes");
    if (auto status = edits.write(doc, live, name, "preview"); !status) return status;
    edits.discard();
    if (!applied() || edits.pending() || edits.canUndo()) return fail("Discard kept Play changes");
    state.scene().append({"Marker", "Cube", 225, 20, 10, 10, "#ffffff"}, state.index);
    live->transform() = state.object()->placement().transform();
    live->transform().position.x = 2.345f;
    live->transform().position.y = -3.f;
    if (auto ok = edits.capturePose(doc, live); !ok) return ok;
    if (edits.changes().size() != 2 || !applied() || live->transform().position.x != 2.345f)
        return fail("Capturing Play pose changed simulation or scene");
    live->transform().position.x = 4;
    live->transform().scale.z = -1;
    if (edits.capturePose(doc, live) || edits.changes().size() != 2)
        return fail("Invalid pose replaced queued changes");
    auto find = [&](unsigned) { return live; };
    if (!edits.undo(doc, find) || edits.pending() || !edits.undo(doc, find, true) ||
        live->transform().position.x != 4 || edits.changes().size() != 2)
        return fail("Undo or Redo of Keep Pose wrote to the simulation");
    edits.changes().back().selected = false;
    if (auto ok = edits.apply(doc); !ok) return ok;
    if (state.object()->x != 235 || state.object()->y != 20 || state.scene().objects.back().x != 335)
        return fail("Pose review lost units, child offset or field selection");
    doc.undo();
    if (!applied() || state.scene().objects.back().x != 225) return fail("Pose undo lost child transform");
    return {};
}
}
