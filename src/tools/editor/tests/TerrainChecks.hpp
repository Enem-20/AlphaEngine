#pragma once
#include "TerrainStudio.hpp"

namespace Editor {
inline Status checkTerrainStudio(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "assets");
    Document document(root / "assets/scenes.json");
    StudioFiles files;
    TerrainProject project;
    if (auto s = project.open(root, {}, document, &files); !s) return s;
    auto& draft = project.draft;
    TerrainMap map;
    TerrainBrush brush;
    if (!map.stroke(draft, brush, 2, 2, true) || !map.stroke(draft, brush, 14, 2, false) ||
        draft.value.height(8, 2) <= 0 || !draft.undo() || draft.value.height(8, 2) != 0 || draft.undo() ||
        !draft.undo(true))
        return fail("Expected one continuous terrain stroke with undo and redo");
    files.modified = [](auto& path) { return path.extension() == ".amesh"; };
    if (project.apply() || !document.edit.scene().objects.empty() || document.dirty ||
        std::filesystem::exists(draft.file))
        return fail("Terrain was partially applied over a modified asset");
    files.modified = {};
    if (auto s = project.apply(); !s) return s;
    auto& scene = document.edit.scene();
    if (!document.dirty || !document.edit.object() || draft.dirty())
        return fail("Terrain did not reach the current scene");
    const auto path = document.edit.object()->model;
    const auto id = document.edit.object()->id;
    const auto count = scene.objects.size();
    if (!std::filesystem::is_regular_file(root / "assets" / path)) return fail("Missing terrain output");
    TerrainProject next;
    if (auto s = next.open(root, draft.file, document, &files); !s) return s;
    if (next.draft.value != draft.value || !map.stroke(next.draft, brush, 6, 8, true))
        return fail("Incorrect terrain reload");
    if (auto s = next.apply(); !s) return s;
    if (scene.objects.size() != count || !document.edit.object() || document.edit.object()->id != id ||
        document.edit.object()->model == path)
        return fail("Terrain duplicated tiles on reapply");
    const auto updated = document.edit.object()->model;
    document.undo();
    if (!document.edit.object() || document.edit.object()->model != path || next.apply())
        return fail("Terrain undo or stale scene guard failed");
    document.undo(true);
    if (!document.edit.object() || document.edit.object()->model != updated) return fail("Terrain redo failed");
    TerrainProject conflict;
    if (auto s = conflict.open(root, draft.file, document); !s) return s;
    if (!writeDocumentFile(root / "assets" / updated, "hand edited") || conflict.apply() ||
        readDocumentFile(root / "assets" / updated).value_or("") != "hand edited")
        return fail("Terrain overwrote a manual change");
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    TerrainStudio studio;
    if (auto s = studio.open(root, draft.file, document); !s) return s;
    for (int i = 0; i < 3; ++i) {
        runtime->draw().begin();
        ui.begin(nullptr);
        ui.mouse = {.x = 400, .y = 340, .pressed = i == 1, .inside = true};
        ui.gestures.wheelX = 400;
        ui.gestures.wheelY = 340;
        ui.gestures.wheel = i - 1;
        studio.draw(ui, {}, nullptr, 0, runtime->draw());
        if (auto s = ui.finish(); !s) return s;
    }
    return {};
}
} // namespace Editor
