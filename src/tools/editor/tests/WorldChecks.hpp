#pragma once
#include "WorldStudio.hpp"

namespace Editor {
inline Status checkWorldDependencies(const std::filesystem::path& root, Scene scene) {
    auto dir = root / "assets";
    std::filesystem::create_directories(dir);
    std::string mesh{"AMO1"};
    mesh.resize(12 + 3 * 32 + 3 * 4);
    mesh[4] = mesh[8] = 3;
    mesh[112] = 1;
    mesh[116] = 2;
    std::string bmp{"BM"};
    bmp.resize(32);
    bmp[18] = 4;
    bmp[22] = 2;
    if (!writeDocumentFile(dir / "world-test.amesh", mesh) ||
        !writeDocumentFile(dir / "world-test.bmp", bmp) ||
        !writeDocumentFile(dir / "world-test.mat", R"({"texture":"world-test.bmp"})"))
        return fail("Could not create world asset fixtures");
    scene.objects.back().model = "world-test.amesh";
    scene.objects.back().material = "world-test.mat";
    Authoring::WorldFiles files;
    Authoring::WorldBake bake;
    bake.regions.resize(1);
    bake.regions.front().objects.push_back(scene.objects.back().id);
    if (auto s = files.inspect(dir, scene); !s) return s;
    auto deps = files.partition(bake);
    if (deps.assets.size() != 2 || deps.largestVram != 140 || deps.largestPsVram != 16)
        return fail("Incorrect world mesh or texture budget");
    if (deps.materials.size() != 1 || deps.materials[0].first != "world-test.mat" || deps.materials[0].second != 1)
        return fail("Missing material texture binding for moving actors");
    const auto forecast = World::Output::forecast(bake, deps);
    auto check = [&](const char* platform, const char* key, unsigned expected) {
        const auto* field = forecast.at(platform).find(key);
        auto* value = field ? field->getIf<std::int64_t>() : nullptr;
        return value && *value == expected;
    };
    if (!check("ps1", "vram", 16) || !check("desktop", "vram", 140) ||
        !check("ps1", "one", bake.forecast(0, true).peak) ||
        !check("desktop", "peak", bake.forecast(0, false).peak))
        return fail("World preflight estimates use an incorrect platform or byte count");
    bake.interests = {8,9};
    auto manifest = World::Output::manifest("WorldFixture", World::Draft{}, bake, deps);
    if (!manifest || !manifest->contains("WorldAssetPlan assets") || !manifest->contains("world-test.bmp") ||
        !manifest->contains("WorldMaterialAsset materials") || !manifest->contains("world-test.mat") ||
        !manifest->contains("interests[]{8,9,}") || !manifest->contains("stateBudget") ||
        deps.costs.size() != 1 || deps.costs[0].psVram != 16)
        return fail("Missing generated world dependencies");
    auto persistent = scene.objects.back();
    persistent.id += 1;
    scene.objects.push_back(persistent);
    if (auto s = files.inspect(dir, scene); !s) return s;
    if (!files.partition(bake).assets.empty()) return fail("Streaming can evict a persistent asset");
    return {};
}

inline Status checkWorldEditor(const std::filesystem::path& root) {
    Document doc(root / "assets/scenes.json");
    auto& scene = doc.edit.scene();
    scene.name = "Room";
    Object wall{"Wall", "Rectangle", 160, 120, 32, 32, "#ffffff"};
    wall.components.push_back({"RigidBody2D", {{"fixed", 1}}});
    scene.append(wall);
    if (auto s = checkWorldDependencies(root, scene); !s) return s;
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
    if (auto status = click(460, 60); !status) return status;
    if (auto status = click(260, 410); !status) return status;
    if (auto status = click(460, 60); !status) return status;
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
    if (!json->contains("\"forecast\"")) return fail("Missing world preflight estimates");
    World::Hashes hashes;
    auto content = World::Draft::parse(*json, hashes);
    if (!content) return fail(content.error());
    if (content->routes.front().points.size() != 2 || hashes.size() != 7 ||
        !readDocumentFile(header).value_or("").contains("route1[]"))
        return fail("World route edit or Undo failed");
    auto elevated = *content;
    elevated.flat = false;
    elevated.routes[0].points[1].y = -2.5f;
    auto encoded = elevated.encode(hashes);
    if (!encoded) return fail(encoded.error());
    auto parsed = World::Draft::parse(*encoded, hashes);
    if (!parsed || parsed->routes != elevated.routes) return fail("World waypoint elevation round trip");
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
