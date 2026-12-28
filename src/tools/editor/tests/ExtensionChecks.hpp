#pragma once

#include "ExtensionPanel.hpp"

namespace Editor {
inline Status checkEditorExtensions(Surface& ui) {
    namespace SDK = Alpha::Engine::Authoring;
    SDK::EditorUI controls(nullptr, [](void*, SDK::EditorUI::Control type, SDK::EditorBox b, std::string_view,
                                      SDK::EditorUI::Tone, bool, bool enabled) {
        return type == SDK::EditorUI::Control::Button && b.x == 40 && enabled;
    }, 80, 80);
    bool flag{};
    unsigned index{};
    constexpr std::string_view choices[]{"A", "B"};
    if (!controls.choice({0,0,80,22}, choices, index) || index!=1 ||
        !controls.toggle({40,22,24,22},"Flag",flag) || !flag ||
        controls.toggle({40,22,24,22},"Flag",flag,false)) return fail("SDK composite controls failed");
    static constexpr SDK::EditorPanel panels[]{
        {"stats", "Stats", [](SDK::EditorContext& editor, SDK::EditorUI& ui) {
            ui.label({0, 0, ui.width, 24}, editor.object);
            if (ui.button({0, 32, ui.width, 24}, "Restore"))
                editor.field("Stats", "amount").set(100);
        }}
    };
    static constexpr SDK::EditorCommand commands[]{
        {"name", "Rename", [](SDK::EditorContext& editor) {
            if (editor.objectId && editor.object == "First" && editor.scene == "Untitled")
                editor.field("Stats", "caption").set(std::string("updated"));
        }},
        {"focus", "Focus", [](SDK::EditorContext& editor) { editor.action("Focus"); }},
        {"invalid", "Out of range", [](SDK::EditorContext& editor) { editor.field("Stats", "amount").set(-10); }}
    };
    static constexpr SDK::EditorFieldInspector fields[]{
        {"Stats", "amount", [](SDK::EditorField& field, SDK::EditorUI& ui) {
            if (ui.button({0, 0, ui.width, ui.height}, "Add one")) field.set(field.value.number + 1);
        }}
    };
    static constexpr SDK::EditorExtensions registry{panels, commands, fields};
    static constexpr SDK::EditorFieldInspector repeated[]{fields[0], fields[0]};
    static constexpr SDK::EditorCommand duplicates[]{commands[0], commands[0]};
    static constexpr SDK::EditorPanel missing[]{{"panel", "Panel", nullptr}};
    static_assert(registry.valid() && !SDK::EditorExtensions{.inspectors = repeated}.valid() &&
                  !SDK::EditorExtensions{.commands = duplicates}.valid() && !SDK::EditorExtensions{.panels = missing}.valid());
    PlayApi api{};
    api.extensions = &registry;
    api.validate = [](const PlayApi::Component& entry) -> Status {
        if (entry.type == "Stats" && entry.fields.front().value < 0) return fail("Negative amount");
        return {};
    };
    Document document({});
    auto& edit = document.edit;
    for (auto name : {"First", "Second"}) {
        Object object{name, "Rectangle", 12, 12, 15, 15, "#ffffff"};
        object.components.push_back({"Stats", {{"amount", 4}, {"caption", 0, "initial"}}});
        edit.scene().append(std::move(object));
    }
    edit.select({0, 1}, 0);
    auto amount = [&](int index) { return edit.scene().objects[index].components.front().fields[0].value; };
    auto caption = [&] { return edit.object()->components.front().fields[1].text; };
    ExtensionPanel host;
    host.open(document);
    if (host.active()) return fail("Opened extensions without a catalog");
    document.catalog = &api;
    std::string dispatched, error;
    auto commit = [&](ExtensionCall& call) {
        call.finish([&](InspectorField field, auto value) {
            auto result = InspectorEdit::apply(document, std::move(field), std::move(value));
            if (!result) error = result.error();
        }, [&](std::string_view command) { dispatched = command; });
    };
    ui.begin(nullptr);
    ui.mouse = {.x = 90, .y = 58, .pressed = true, .inside = true};
    if (ExtensionPanel::inspect(document, ui, {70, 50, 125, 24}, "Stats", "caption", commit) ||
        !ExtensionPanel::inspect(document, ui, {70, 50, 125, 24}, "Stats", "amount", commit) ||
        amount(0) != 5 || amount(1) != 5 || !document.dirty)
        return fail("Custom inspector did not use the selection");
    document.undo();
    if (amount(0) != 4 || amount(1) != 4) return fail("Custom inspector bypassed undo");
    if (!host.action(document, "Command/name", commit) || caption() != "updated")
        return fail("Extension command lost a text edit");
    document.undo();
    if (caption() != "initial") return fail("Extension text undo failed");
    const auto before = document.revision();
    if (!host.action(document, "Command/invalid", commit) || error.empty() || amount(0) != 4 ||
        amount(1) != 4 || document.revision() != before) return fail("Extension skipped validation");
    if (!host.action(document, "Command/focus", commit) || dispatched != "Focus" ||
        host.action(document, "Command/missing", commit)) return fail("Incorrect extension command dispatch");
    if (!host.action(document, "Panel/stats", commit) || !host.active()) return fail("Missing extension panel");
    ui.begin(nullptr);
    ui.mouse = {.x = float(ui.width / 2), .y = float((ui.height - 474) / 2 + 86), .pressed = true, .inside = true};
    host.draw(document, ui, nullptr, commit);
    if (amount(0) != 100 || amount(1) != 100) return fail("Panel did not update selected components");
    document.undo();
    api.extensions = nullptr;
    host.draw(document, ui, nullptr, commit);
    if (host.active() || amount(0) != 4 || host.action(document, "Command/name", commit))
        return fail("Retained a stale extension after module replacement");
    ui.begin(nullptr);
    return {};
}
}
