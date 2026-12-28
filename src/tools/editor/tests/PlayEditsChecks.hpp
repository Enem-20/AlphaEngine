#pragma once

#include "PlayEdits.hpp"
#include <Alpha/Engine/Material.hpp>

namespace Editor {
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
    if (!doc.dirty || edits.pending() || !applied()) return fail("Play copied unselected or simulated values");
    doc.undo();
    if (state.object()->x != 10 || state.object()->scaleX != 1 || state.object()->components[0].fields[1].value != 1)
        return fail("Play changes were not a single Undo operation");
    doc.undo(true);
    if (!applied()) return fail("Cannot redo Play changes");
    if (auto status = edits.write(doc, live, name, "preview"); !status) return status;
    edits.discard();
    if (!applied() || edits.pending()) return fail("Discard kept Play changes");
    return {};
}
}
