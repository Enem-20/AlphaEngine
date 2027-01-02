#pragma once
#include "MegaDriveInspector.hpp"
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {
inline Status checkMegaDriveInspector(Surface& ui, const std::filesystem::path& root) {
    using S = MegaDriveProfile::Support;
    using Alpha::Engine::writeDocumentFile;
    EditorProject game;
    game.root = root / "desktop";
    if (MegaDriveInspector::open(game)) return fail("Unexpected desktop cartridge inspection");
    game.root = root;
    const auto manifest = root / "game.megadrive.json";
    const auto file = root / "assets/scenes/Level.json";
    if (auto s = writeDocumentFile(manifest, R"({"scene":"assets/scenes/Level.json","capacity":65536})"); !s)
        return s;
    auto target = MegaDriveProfile::read(game);
    if (!target || target->error.empty()) return fail("Invalid cartridge capacity accepted");
    for (const char* key : {"components", "baked", "actors"}) {
        const auto conflict = std::string(R"({"scene":"assets/scenes/Level.json","omitted":["Motion"],")") +
                              key + R"(":["Motion"]})";
        if (auto s = writeDocumentFile(manifest, conflict); !s) return s;
        target = MegaDriveProfile::read(game);
        if (!target || !target->error.contains("Motion")) return fail("Conflicting cartridge omission accepted");
    }
    constexpr auto text = R"({"scene":"assets/scenes/Level.json","adapter":"game/Bake.hpp",
        "components":["Motion","Body"],"baked":["Art"],"actors":["Motion"],"omitted":["Fog"],
        "systems":["MoveSystem"],"capacity":1})";
    if (auto s = writeDocumentFile(manifest, text); !s) return s;
    target = MegaDriveProfile::read(game);
    if (!target || !target->error.empty() || target->scene != file || target->capacity != 1 ||
        target->systems.size() != 1 || target->support("Motion") != S::Shared ||
        target->support("Art") != S::Baked || target->support("Lua/run.lua") != S::Unsupported ||
        target->support("Sprite") != S::Unmapped || target->support("Fog") != S::Omitted)
        return fail("Cartridge manifest not reflected in inspector");

    Document doc(root / "assets/scenes.json");
    auto& scene = doc.edit.scene();
    scene.canvasHeight = 224;
    auto append = [&](int parent = -1) {
        return scene.append({"Hero", "Rectangle", 8, 20, 16, 24, "#ffffff"}, parent);
    };
    const int player = append();
    scene.objects[player].components.emplace_back("Motion");
    scene.objects[player].components.emplace_back("Body");
    scene.objects[player].components.emplace_back("Fog");
    const int prefab = append();
    scene.objects[prefab].components.emplace_back("NetworkPrefab");
    const int child = append(prefab);
    scene.objects[child].components.emplace_back("Motion");
    auto report = MegaDriveReport::inspect(*target, scene, file);
    if (report.excluded != 2 || report.shared != 1 || report.actors != 1 || report.errors ||
        report.omitted != 1 || report.warnings != 1)
        return fail("Cartridge pool must count instances, excluding prefab subtrees");
    const int second = append();
    scene.objects[second].components.emplace_back("Body");
    report = MegaDriveReport::inspect(*target, scene, file);
    if (report.errors != 1 || report.shared != 2 || report.findings.back().index != second ||
        !MegaDriveReport::inspect(*target, scene, root / "another.json").otherScene)
        return fail("Cartridge capacity or scene mismatch");

    scene.objects.resize(1);
    scene.objects[player].components.clear();
    scene.objects[player].components.emplace_back("Sprite");
    doc.edit.select({player}, player);
    MegaDriveInspector panel({});
    int selected = -1;
    auto draw = [&](bool dragging = false, float x = 0, float y = 0) {
        ui.begin(nullptr);
        ui.mouse = {.x=x, .y=y, .pressed=x>0, .inside=true};
        return panel.draw(ui, doc, 10, 340, dragging, selected);
    };
    if (draw() || panel.report().actors != 1 || panel.report().errors) return fail("Valid actor rejected");
    doc.store("Enlarge actor");
    scene.objects[player].width = 17;
    if (draw() || panel.report().errors != 1) return fail("Missed unsaved actor change");
    scene.objects[player].width = 16;
    if (draw(true) || panel.report().errors) return fail("Stale actor warning during drag");
    scene.objects[player].width = 17;
    if (!draw(false, 150, 52) || !panel.expanded() || panel.report().errors != 1)
        return fail("Cartridge inspector did not open or refresh");
    if (!draw(false, 30, 72 + 5*23 + 10) || panel.expanded() || selected != player)
        return fail("Cannot jump to actor from cartridge inspector");
    scene.objects[player].width = 16;
    for (int i = 1; i < 41; ++i) {
        const int index = append();
        scene.objects[index].components.emplace_back("Sprite");
    }
    report = MegaDriveReport::inspect({}, scene, file);
    if (report.actors != 41 || report.errors || report.warnings != 2)
        return fail("Expected sprite table and scanline warnings");
    ui.begin(nullptr);
    return {};
}
}
