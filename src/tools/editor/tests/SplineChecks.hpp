#pragma once
#include "Creator.hpp"
#include "SplineHandles.hpp"
#include "StageEditors.hpp"

namespace Editor {
inline Status checkSplineEditing(Surface &ui, const std::filesystem::path &root) {
    Creator creator(root);
    creator.choose(Creator::Spline);
    if (auto s = creator.save(0, "Run", {0, 0, -5}); !s)
        return s;
    if (!AssetStages::supports(creator.path(), root / "assets") || creator.save(0, "Run"))
        return fail("Spline file handling");
    ScriptInspector source;
    source.browse(creator.path());
    if (!source.active)
        return fail(source.info);
    source.hide();
    const auto initial = source.document().text;
    SplineDraft draft;
    unsigned writes{};
    if (auto s = draft.open(initial,
                            [&](const auto &text) {
                                ++writes;
                                source.replaceAll(text);
                            });
        !s)
        return s;
    if (draft.asset().scene != "Run" || draft.asset().points.size() != 2 || draft.remove() || writes)
        return fail("Invalid spline edit reached the document");
    const Box view{60, 60, 640, 360};
    Object camera{.name = "Lens", .parts = "Camera", .width = 60, .height = 100, .color = "#ffffff", .id = 1};
    Transform eye;
    SplineHandles handles;
    auto point = TransformTool::project(eye, camera, view, draft.asset().points.front());
    GameFrame frame;
    auto input = [&](float dx, bool press, bool release) {
        ui.begin(nullptr);
        ui.mouse = {
            .x = point.x + dx, .y = point.y, .down = !release, .pressed = press, .released = release, .inside = true};
        return handles.draw(frame, ui, view, eye, camera, draft, true, .25f);
    };
    if (!input(0, true, false) || !input(40, false, false) || !handles.cancel() || !input(40, false, true) || writes)
        return fail("Cancelled spline drag wrote to history");
    if (!input(0, true, false) || !input(15, false, false) || !input(45, false, true) || writes != 1 ||
        source.document().text == initial || draft.asset().points[0].x <= -1)
        return fail("Spline drag did not publish once on release");
    auto moved = source.document().text;
    auto load = [&](auto &text) { return draft.load(text); };
    if (!changeStageText(source, false, load) || source.document().text != initial ||
        !changeStageText(source, true, load) || source.document().text != moved)
        return fail("Spline undo/redo did not restore the authored points");
    if (!draft.add({2, 0, -6}) || !draft.reorder(-1) || draft.selected() != 1 || !draft.remove() ||
        draft.asset().points.size() != 2 || draft.load("{}") || draft.asset().points.size() != 2)
        return fail("Spline point ordering and recovery");
    if (!draft.insert() || draft.selected() != 1 || draft.asset().points.size() != 3)
        return fail("Spline insertion");
    ui.begin(nullptr);
    return {};
}
} // namespace Editor
