#pragma once
#include "WorldStudio.hpp"

namespace Editor {
inline Status checkWorldEditor(const std::filesystem::path& root) {
    Document doc(root / "assets/scenes.json");
    auto& scene = doc.edit.scene();
    scene.name = "Room";
    Object wall{"Wall", "Rectangle", 160, 120, 32, 32, "#ffffff"};
    wall.components.push_back({"RigidBody2D", {{"fixed", 1}}});
    scene.append(wall);
    auto source = Authoring::WorldScene::capture(scene, true);
    if (source.objects.size() != 1 || source.objects.front().role != Authoring::WalkRole::Wall)
        return fail("World did not capture fixed body");
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    StudioFiles files;
    WorldStudio editor;
    if (auto status = editor.open(root, {}, doc, &files); !status) return status;
    auto click = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse.x = x;
        ui.mouse.y = y;
        ui.mouse.pressed = true;
        ui.mouse.inside = true;
        editor.draw(ui, nullptr, 0);
        return ui.finish();
    };
    if (auto status = click(260, 410); !status) return status;
    if (auto status = click(735, 410); !status) return status;
    if (auto status = click(258, 20); !status) return status;
    if (auto status = click(338, 20); !status) return status;
    auto header = root / "src/worlds/World1.hpp", map = root / "assets/worlds/World1.world.json",
         chunk = root / "assets/worlds/World1/chunk-0.bin";
    files.modified = [&](const auto& path) { return path == chunk; };
    if (editor.save() || std::filesystem::exists(map)) return fail("World saved over an open file");
    files.modified = {};
    if (auto status = editor.save(); !status) return status;
    if (!files.changes.contains(header) || !files.changes.contains(chunk) || !files.changes.contains(map))
        return fail("Incomplete world transaction");
    auto json = readDocumentFile(map);
    if (!json) return fail(json.error());
    World::Hashes hashes;
    auto content = World::Draft::parse(*json, hashes);
    if (!content) return fail(content.error());
    if (content->routes.front().points.size() != 2 || hashes.size() != 7 ||
        !readDocumentFile(header).value_or("").contains("route1[]"))
        return fail("World route edit or Undo failed");
    WorldStudio next;
    if (auto status = next.open(root, {}, doc); !status) return status;
    if (auto status = next.save(); !status) return status;
    if (std::filesystem::exists(root / "assets/worlds/World2.world.json"))
        return fail("Tools created duplicate world for one scene");
    scene.canvasWidth = 160;
    scene.canvasHeight = 120;
    WorldStudio smaller;
    if (auto status = smaller.open(root, map, doc); !status) return status;
    if (smaller.save()) return fail("Saved route outside resized map");
    if (!writeDocumentFile(chunk, "manual") || next.save() || readDocumentFile(chunk).value_or("") != "manual")
        return fail("Overwrote a changed world chunk");
    return runtime->shutdown();
}
} // namespace Editor
