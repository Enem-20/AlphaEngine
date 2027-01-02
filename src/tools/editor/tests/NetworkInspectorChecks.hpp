#pragma once

#include "ComponentInspector.hpp"
#include "InspectorEdit.hpp"

namespace Editor {
inline Status checkNetworkInspector(Surface& ui, const std::filesystem::path& dir) {
    using Network = NetworkAuthoring;
    using Attach = ComponentAttachment;
    PlayApi api{};
    api.allow = [](const auto&, const auto&) { return true; };
    api.current = [](GameObject*, const auto&, const auto& field) { return field.value; };
    api.describe = [](std::vector<ComponentSource>& out) {
        out.emplace_back().value = {"NetworkIdentity", {{"networkId", 0}, {"fields", 0, ""}}};
        out.emplace_back().value = {"NetworkSession", {{"role", 0}}};
        out.back().choices = {{"role", "Offline", 0}, {"role", "Server", 1}, {"role", "Client", 2}};
        out.emplace_back().value.type = "NetworkTransform";
        out.emplace_back().value.type = "NetworkAnimator";
        out.emplace_back().value = {"NetworkPrefab", {{"capacity", 8}}};
        out.emplace_back().value = {"NetworkPrediction", {{"player", 1}, {"speed", 5}}};
        out.emplace_back().value = {"Stats", {{"hp", 10}, {"alive", 1}, {"name", 0, "Test"}}};
        out.back().replicable = {"Stats.hp", "Stats.alive"};
        out.emplace_back().value.type = "Other";
        out.back().replicable = {"Other.hp"};
    };
    Document doc(dir / "scenes.json");
    doc.catalog = &api;
    doc.edit.scene().append({"First", "Rectangle", 0, 0, 10, 10, "#ffffff"});
    doc.edit.scene().append({"Second", "Rectangle", 0, 0, 10, 10, "#ffffff"});
    doc.edit.select({0}, 0);
    ComponentInspector panel;
    panel.refresh(api, doc);
    auto add = [&](std::string_view type) {
        return Attach::apply(doc, *doc.edit.object(), panel.find(type)->value);
    };
    auto selected = [&] { return Network::selected(doc.edit.object()->components.front()); };
    if (add("NetworkTransform") || !add("NetworkIdentity") || add("NetworkAnimator") || !add("Stats"))
        return fail("Network component dependencies");
    auto click = [&](int row, int x = 25) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(34 + row * 30 + 12), .pressed = true, .inside = true};
        std::string focus, draft;
        panel.draw(ui, doc, {20, 360, 0}, nullptr, focus, draft, [](auto&&...) {}, [](auto&&...) {},
                   [](Box, auto, auto) { return false; });
    };
    click(3);
    click(4);
    if (selected() != "Stats.hp,Stats.alive") return fail("Inspector did not select reflected number and bool");
    click(3);
    if (selected() != "Stats.alive") return fail("Unchecked field affected other fields");
    doc.undo();
    if (selected() != "Stats.hp,Stats.alive") return fail("Network selection undo");
    doc.undo(true);
    if (selected() != "Stats.alive") return fail("Network selection redo");
    click(6, 350);
    if (!selected().empty() || doc.edit.object()->components.size() != 1) return fail("Detached network field");
    doc.undo();
    if (selected() != "Stats.alive" || doc.edit.object()->components.size() != 2)
        return fail("Removing a replicated component should be one undo step");
    doc.edit.object()->components.front().fields.back().text = "Stats.alive,Other.hp,Stats.name";
    if (Network::validate(doc.edit.scene(), &api)) return fail("Accepted missing component and text field");
    click(5);
    click(5);
    if (selected() != "Stats.alive") return fail("Cannot clear stale network bindings");
    if (!add("NetworkTransform") || !add("NetworkSession")) return fail("Cannot attach network settings");
    click(14, 150);
    if (!panel.choicesOpen()) return fail("Network role selector missing");
    ui.mouse.y += 60;
    int choice = -1;
    panel.drawChoices(ui, doc, nullptr, [&](const auto& field, double role) {
        if (field.label() == "NetworkSession.role") choice = int(role);
    });
    if (choice != 1) return fail("Network role was not mapped to Server");
    click(0, 350);
    if (panel.attachmentError.empty() || !Network::find(*doc.edit.object(), "NetworkIdentity"))
        return fail("Removed a required network identity");
    doc.edit.select({1}, 1);
    if (add("NetworkSession") || !add("NetworkIdentity")) return fail("Network session multiplicity");
    auto id = InspectorField::component("NetworkIdentity", "networkId");
    if (id.liveEditable() || InspectorEdit::apply(doc, id, doc.edit.scene().objects[0].id) ||
        !InspectorEdit::apply(doc, id, 101))
        return fail("Duplicate or read-only network ID");
    if (add("NetworkPrediction") || !add("NetworkTransform") || !add("NetworkPrediction") ||
        !add("NetworkPrefab") || !Network::validate(doc.edit.scene(), doc.catalog))
        return fail("Invalid prediction dependencies");
    const auto root = doc.edit.object()->id;
    doc.edit.select({0}, 0);
    if (!add("NetworkPrediction") || !Network::validate(doc.edit.scene(), doc.catalog))
        return fail("One player must be able to control multiple actors");
    doc.edit.object()->parent = root;
    if (Network::validate(doc.edit.scene(), doc.catalog)) return fail("Session inside replica hierarchy");
    doc.edit.object()->parent = 0;
    doc.edit.scene().append({"Child", "Rectangle", 0, 0, 10, 10, "#ffffff"});
    doc.edit.scene().objects.back().parent = root;
    if (!Network::validate(doc.edit.scene(), doc.catalog)) return fail("Invalid network prefab branch");
    if (auto result = doc.save(); !result) return result;
    SceneFiles files;
    auto restored = files.load<Project>(doc.path(), validator(nullptr));
    if (!restored) return fail(restored.error());
    const auto* identity = Network::find(restored->scenes.front().objects.front(), "NetworkIdentity");
    const auto& objects = restored->scenes.front().objects;
    if (objects.size() != 3 || objects.back().parent != root || !Network::find(objects[1], "NetworkPrefab") ||
        !Network::find(objects[1], "NetworkPrediction")) return fail("Lost predicted hierarchy on save");
    if (!identity || Network::selected(*identity) != "Stats.alive") return fail("Lost network field on save");
    return {};
}
}
