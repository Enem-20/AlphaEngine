#pragma once
#include "ScriptInspector.hpp"
#include "WorkspaceChrome.hpp"

namespace Editor {
inline Status checkCodeNavigation(Surface& ui, const std::filesystem::path& dir) {
    using Key = Alpha::Engine::Key;
    using Mod = Alpha::Engine::KeyModifier;
    const auto source = dir / "navigation.cpp", header = dir / "navigation.hpp";
    const std::string text = "#include \"navigation.hpp\"\n#include <vector>\n#include \"missing-abc.hpp\"\n"
                             "/*\n#include \"navigation.hpp\"\n*/\nint main() {}\n";
    if (auto status = writeDocumentFile(source, text); !status) return status;
    if (auto status = writeDocumentFile(header, "// sample\nint value;\n"); !status) return status;
    ScriptInspector editor;
    const auto& doc = editor.document();
    auto key = [&](Key code, Mod mod = {}) { editor.input({{code, mod}, {}}); };
    auto click = [&](int column, int line, bool press) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(1048 + column * 9), .y = float(110 + line * 20), .pressed = press, .inside = true};
        ui.gestures.control = true;
        editor.draw(ui, 1000);
        return ui.cursor();
    };
    auto arrow = [&](bool forward) {
        ui.begin(nullptr);
        ui.mouse = {.x = forward ? 144.f : 114.f, .y = 16, .pressed = true, .inside = true};
        WorkspaceChrome::navigation(ui, {100, 4, 56, 24}, editor, true);
    };
    editor.browse(source);
    if (!editor.active || editor.canTravel(false) || editor.canTravel(true)) return fail("Initial code history");
    editor.splice(text.size(), text.size(), "// draft");
    if (click(15, 0, false) != CursorShape::Hand || click(15, 4, false) == CursorShape::Hand)
        return fail("Header hover ignored source context");
    click(15, 0, true);
    if (doc.path != header || doc.readOnly || !editor.canTravel(false)) return fail("Ctrl-click project include");
    editor.selectText(10, 13);
    arrow(false);
    if (doc.path != source || doc.cursor != 15 || doc.text != text + "// draft" || !editor.canTravel(true))
        return fail("Back lost position or draft");
    arrow(true);
    if (doc.path != header || doc.selection() != "int") return fail("Forward lost selection");
    key(Key::Left, Mod::Alt);
    editor.selectText(doc.lineStart(2) + 13, doc.lineStart(2) + 13);
    key(Key::F12);
    if (doc.path != source || !editor.canTravel(true) || editor.canTravel(false)) return fail("Missing header changed history");
    key(Key::Right, Mod::Alt);
    if (doc.path != header) return fail("Alt+Right");
    key(Key::Left, Mod::Alt);
    key(Key::G, Mod::Control);
    editor.input({{}, "7"});
    key(Key::Enter);
    if (editor.canTravel(true) || doc.row(doc.cursor) != 6) return fail("Go to line did not branch");
    key(Key::Left, Mod::Alt);
    if (doc.row(doc.cursor) != 2) return fail("Alt+Left after Go to line");
    if (!project.sdk.empty()) {
        const auto sdk = HeaderNavigation::resolve(source, {"Alpha/Engine/CameraProjection2D.hpp", 0, 0, true});
        if (sdk.empty()) return fail("SDK include not resolved");
        editor.browse(sdk);
        if (doc.path != sdk || !doc.readOnly) return fail("SDK header is editable");
        editor.input({{}, "change"});
        key(Key::Enter);
        if (doc.dirty() || doc.cursor != 0) return fail("Read-only header modified");
        key(Key::Left, Mod::Alt);
    }
    auto standard = HeaderNavigation::resolve(source, {"vector", 0, 0, true});
    if (!standard.empty()) {
        click(12, 1, true);
        if (doc.path != standard || !doc.readOnly) return fail("Ctrl-click standard header");
        key(Key::Left, Mod::Alt);
    }
    if (doc.path != source || !doc.dirty()) return fail("Draft lost when visiting header");
    key(Key::F, Mod::Control);
    editor.input({{}, "main"});
    key(Key::Z, Mod::Control);
    if (!doc.dirty()) return fail("Find undo changed the source");
    key(Key::Escape);
    editor.undo(false);
    if (doc.text != text) return fail("History broke undo");
    editor.selectText(2, 5);
    editor.browse(source, "main", text.find("main"));
    if (doc.selection() != "main") return fail("Same-file search");
    key(Key::Left, Mod::Alt);
    if (doc.cursor != 2 || doc.anchor != 5) return fail("Same-file selection lost");
    editor.splice(text.size(), text.size(), "// draft");
    editor.browse(header);
    std::error_code error;
    std::filesystem::rename(source, dir / "navigation-moved.cpp", error);
    if (error) return fail("Test file move");
    key(Key::Left, Mod::Alt);
    if (doc.path != source || doc.text != text + "// draft") return fail("Missing file hid a draft");
    CodeViewport viewport;
    viewport.first = 3;
    viewport.left = 5;
    CodeDocument restored;
    restored.install(source, text);
    const auto previous = CodeNavigation::capture(restored, viewport);
    viewport.first = viewport.left = 0;
    previous.restore(restored, viewport);
    if (viewport.first != 3 || viewport.left != 5) return fail("Scroll position lost");
    CodeDocument synced;
    synced.install("sample.cpp", "//я");
    synced.move(synced.text.size());
    synced.acceptSaved("// я");
    synced.replace("!");
    if (synced.text != "// !я") return fail("External edit placed cursor inside UTF-8");
    ui.begin(nullptr);
    return {};
}
}
