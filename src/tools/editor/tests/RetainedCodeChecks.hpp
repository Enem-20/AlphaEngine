#pragma once

#include "EditorStyle.hpp"

namespace Editor {
inline Status checkRetainedCode(Document& document, ComponentInspector& components, PlaySession& play,
                                Runtime& runtime, PlayModules& modules, const std::filesystem::path& dir) {
    const auto first = dir / "retained-a.txt", second = dir / "retained-b.txt";
    if (!writeDocumentFile(first, "original") || !writeDocumentFile(second, "original"))
        return fail("Cannot prepare retained code documents");
    Surface ui(runtime);
    PanelLayout panels(false);
    ScriptInspector script;
    script.browse(first);
    if (!script.active || script.document().path != first) return fail("Cannot open retained code document");
    EditorStyle style;
    style.example = true;
    CodeDocument source;
    source.install(EditorStyleSource::examplePath(), {});
    auto layout = [&](std::string expression) {
        source.move(0);
        source.move(source.text.size(), true);
        source.replace("local n=0 editor:layout(Label{retain=true,text=function() "
                       "n=n+1 return string.format('%d/',n)..(" + expression + ") end})");
    };
    auto check = [&](std::string_view expected) -> Status {
        ui.begin(nullptr);
        EditorFrame frame(document, components, script, ui, play, runtime, nullptr);
        style.refresh(source, frame, modules);
        if (!style.update(1.f / 60, ui, panels, frame) || !style.error.empty())
            return fail("Cannot update retained code layout: " + style.error);
        const auto& items = frame.drawing.items;
        if (!frame.retain || items.size() != 1) return fail("Expected a single retained code label");
        if (items.front().text != expected)
            return fail("Expected retained code label " + std::string(expected) + ", got " + items.front().text);
        style.finish(frame);
        return {};
    };
    layout("editor.state.file");
    if (auto status = check("1/" + first.lexically_relative(project.root).generic_string()); !status) return status;
    script.browse(second);
    if (auto status = check("2/" + second.lexically_relative(project.root).generic_string()); !status) return status;
    script.replaceAll("same path");
    if (auto status = check("2/" + second.lexically_relative(project.root).generic_string()); !status) return status;
    script.undo(false);

    layout("string.format('%d',editor.state.fileCount)");
    if (auto status = check("1/" + std::to_string(script.files().size())); !status) return status;
    script.refresh();
    if (auto status = check("2/" + std::to_string(script.files().size())); !status) return status;

    layout("'plain'");
    if (auto status = check("1/plain"); !status) return status;
    script.replaceAll("draft");
    if (auto status = check("1/plain"); !status) return status;
    script.undo(false);
    if (auto status = check("1/plain"); !status) return status;

    layout("editor.state.unsaved and 'dirty' or 'clean'");
    if (auto status = check("1/clean"); !status) return status;
    script.replaceAll("draft");
    if (auto status = check("2/dirty"); !status) return status;
    script.replaceAll("other");
    if (auto status = check("2/dirty"); !status) return status;
    script.save();
    if (auto status = check("3/clean"); !status) return status;

    layout("editor.state.code");
    if (auto status = check("1/other"); !status) return status;
    script.replaceAll("first");
    if (auto status = check("2/first"); !status) return status;
    script.replaceAll("final");
    if (auto status = check("3/final"); !status) return status;
    script.undo(false);
    if (auto status = check("4/first"); !status) return status;
    if (auto status = check("4/first"); !status) return status;

    layout("editor:history('Code').head == editor:history('Code').saved and 'saved' or 'modified'");
    if (auto status = check("1/modified"); !status) return status;
    script.save();
    return check("2/saved");
}
}
