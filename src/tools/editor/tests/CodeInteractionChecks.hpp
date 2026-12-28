#pragma once
#include "CodeViewport.hpp"

namespace Editor {
inline Status checkCodeInteractions(Surface& ui) {
    DocumentSession session;
    auto& doc = session.current();
    doc.install("pointer.cpp", "\tobject.start(); // start\n\"start\" 45 if\nlast");
    CodeViewport viewport;
    CodeDiagnostics diagnostics;
    CodeServices services;
    if (services.enabled()) services.toggle(); // Do not launch a real server in a pointer test.
    services.observe(session);
    CodeSearch search;
    ContextMenu<EditorCommand> context;
    auto draw = [&](int x, int y, bool control = false, bool pressed = false) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = pressed, .inside = true};
        ui.gestures.control = control;
        viewport.draw(ui, doc, 1000, 100, {}, search, diagnostics, context, services);
        return ui.cursor();
    };
    const int lastPixel = 1048 + 16 * 9 - 1;
    if (draw(lastPixel, 110) != CursorShape::Text) return fail("Code has no text cursor");
    auto rows = viewport.pageRows;
    diagnostics.build(doc, 2, "unknown argument");
    if (draw(lastPixel, 110, true) != (services.canNavigate() ? CursorShape::Hand : CursorShape::Text) ||
        viewport.pageRows != rows)
        return fail("Diagnostic moved the first row or broke Ctrl-hover on the last glyph");
    for (auto [column, y] : {std::pair{0, 110}, {10, 110}, {16, 110}, {22, 110}, {3, 130}, {8, 130}, {11, 130}})
        if (draw(1048 + column * 9, y, true) != CursorShape::Text)
            return fail("Ctrl-hover linked a non-identifier");
    if (draw(1010, 110) != CursorShape::Arrow) return fail("Text cursor leaked into the gutter");
    draw(ui.width - 42, ui.height - 38, false, true);
    auto expanded = viewport.pageRows;
    if (expanded >= rows || draw(1060, ui.height - 48 - 88 + 10, false, true) != CursorShape::Hand ||
        doc.cursor != doc.lineStart(2))
        return fail("Cannot navigate from the issues list");
    doc.replace("x");
    draw(1060, 110);
    if (!diagnostics.message().empty() || viewport.pageRows != expanded)
        return fail("Clearing a diagnostic resized the open list");
    viewport.issues.close();
    doc.replace(" runtime.draw(");
    draw(1060, 110);
    if (viewport.pageRows != rows || doc.hint().empty()) return fail("Signature help changed code layout");
    int offset{};
    ui.begin(nullptr);
    ui.mouse = {.x = 75, .y = 50, .inside = true};
    ui.region({70, 40, 100, 25}, 0, 0, 100, 25, [&] {
        TextInput::field(ui, {0, 0, 100, 25}, doc, offset, false, {});
    });
    if (ui.cursor() != CursorShape::Text) return fail("Missing I-beam in a nested text field");
    ui.begin(nullptr);
    if (ui.cursor() != CursorShape::Arrow) return fail("Cursor persisted across UI frames");
    return {};
}
}
