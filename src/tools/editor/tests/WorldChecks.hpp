#pragma once
#include "WorldStudio.hpp"
#include "RouteTool.hpp"

namespace Editor {
inline Status checkRouteTool(Runtime& runtime, Surface& ui, const std::filesystem::path& root) {
    Document doc(root / "route.json");
    Object item{"Guard", "Cube", 0, 0, 100, 100, "#ffffff"};
    item.components.push_back({"Patrol", {{"pause", .5}}});
    doc.edit.index = doc.edit.scene().append(item);
    Object camera{"Camera", "Camera", 0, 0, 60, 100, "#ffffff"};
    Transform eye{{0, 0, 6}};
    RouteTool tool;
    auto route = [&] { return Authoring::WorldWaypoints::read(doc.edit.object()->components.front()); };
    const Box frame{0, 0, 640, 480};
    auto input = [&](int x, int y, bool press = true, bool shift = false, bool release = false) -> Status {
        ui.begin(nullptr);
        ui.mouse.x = x;
        ui.mouse.y = y;
        ui.mouse.inside = true;
        ui.mouse.pressed = press;
        ui.mouse.down = !release;
        ui.mouse.released = release;
        ui.gestures.shift = shift;
        if (!tool.capture(ui, frame, doc, true)) return fail("Route tool lost capture");
        tool.draw(runtime.draw(), ui, frame, doc, eye, camera, .25f, false);
        return ui.finish();
    };
    if (auto s = input(20, 15); !s) return s;
    if (auto s = input(320, 240); !s) return s;
    if (auto s = input(390, 240); !s) return s;
    if (route().count != 2 || route().points[1].x != 1) return fail("Patrol snap failed");
    if (auto s = input(390, 240, true, true); !s) return s;
    if (auto s = input(390, 210, false); !s) return s;
    if (auto s = input(390, 170, false, false, true); !s) return s;
    if (route().points[1].y != 1 || doc.edit.object()->components.front().fields.front().value != .5)
        return fail("Route drag lost height or another property");
    doc.undo();
    if (route().points[1].y != 0 || route().count != 2) return fail("Route drag did not undo in one step");
    doc.undo(true);
    if (auto s = input(390, 170); !s) return s;
    if (auto s = input(90, 16); !s) return s;
    if (route().count != 1) return fail("Drop patrol point failed");
    if (tool.capture(ui, frame, doc, false)) return fail("Route tool captured read-only scene");
    doc.edit.object()->components.front() = {"NavLink", {{"kind", Physics::NavLink::Jump}, {"arc", 2}}};
    if (auto s = input(20, 15); !s) return s;
    if (auto s = input(250, 240); !s) return s;
    if (auto s = input(460, 240); !s) return s;
    if (auto s = input(90, 16); !s) return s;
    float peak{};
    route().segments([&](Vec3, Vec3 b) { peak = std::max(peak, b.y); });
    if (route().points[0].x != 2 || route().points[1].x != -1 || peak != 2)
        return fail("Navigation endpoint editing or jump preview failed");
    auto source = Authoring::WorldScene::capture(doc.edit.scene(), false);
    if (source.objects.empty() || source.objects[0].role != Authoring::WalkRole::Ignore)
        return fail("World baker captured dynamic link geometry as a permanent wall");
    return {};
}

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

inline Status checkNavigationTool(Surface& ui) {
    using namespace Authoring;
    WorldSource source{.name="Walk",.flat=true,.width=10,.height=8};
    StudioDocument<World::Draft> doc;
    auto& draft = doc.value;
    draft.flat = true;
    draft.scene = source.name;
    auto& settings = draft.settings;
    settings.pitch = 1;
    auto baked = WorldBuilder::bake(source,settings);
    if (!baked) return fail(baked.error());
    World::NavigationTool tool;
    tool.scan(baked->grid);
    tool.probe(baked->grid,{1,1},true);
    tool.probe(baked->grid,{8,1},true);
    if (!tool.canSave() || tool.path().size()!=2 || tool.islands()!=1 || tool.size(1)!=80)
        return fail("Navigation preview did not follow the open grid");
    ui.begin(nullptr);
    ui.mouse = {.x=134,.y=10,.pressed=true,.inside=true};
    int y{};
    tool.panel(ui,y,doc,&baked->grid);
    if (auto s = ui.finish(); !s) return s;
    tool.hover = WorldTile{4,0};
    if (tool.click(baked->grid,doc)) return fail("Exclusion committed before picking its second corner");
    tool.hover = WorldTile{4,7};
    if (!tool.click(baked->grid,doc) || settings.exclusions.size()!=1)
        return fail("Navigation exclusion edit failed");
    auto saved = draft.encode({});
    World::Hashes hashes;
    if (!saved || World::Draft::parse(*saved,hashes).value_or(World::Draft{}) != draft)
        return fail("World navigation exclusions did not round-trip");
    baked = WorldBuilder::bake(source,settings);
    if (!baked) return fail(baked.error());
    tool.scan(baked->grid);
    tool.probe(baked->grid,{1,1},true);
    tool.probe(baked->grid,{8,1},true);
    if (tool.canSave() || !tool.warning() || tool.islands()!=2 || tool.size(1)!=32 ||
        tool.size(2)!=40 || tool.label(baked->grid,{4,1}) || baked->walkable!=72)
        return fail("Disconnected navigation islands were still reachable");
    if (!doc.undo() || !settings.exclusions.empty() || !doc.undo(true) || settings.exclusions.size()!=1)
        return fail("Navigation exclusion was not a single reversible edit");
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
    if (auto s = checkNavigationTool(ui); !s) return s;
    if (auto s = checkRouteTool(*runtime, ui, root); !s) return s;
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
    if (auto status = click(560, 60); !status) return status;
    if (auto status = click(260, 410); !status) return status;
    if (auto status = click(735, 410); !status) return status;
    if (auto status = click(560, 60); !status) return status;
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
