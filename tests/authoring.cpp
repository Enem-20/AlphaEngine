#include "Check.hpp"
#include <Alpha/Engine/Authoring/AssetImport.hpp>
#include <Alpha/Engine/Authoring/DialogueGraphLocales.hpp>
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include <Alpha/Engine/Authoring/Origin.hpp>
#include <Alpha/Engine/Authoring/SceneBuild.hpp>
#include <Alpha/Engine/Authoring/SceneObject.hpp>
#include <Alpha/Engine/Authoring/SceneLighting.hpp>
#include <Alpha/Engine/Authoring/SceneFiles.hpp>
#include <Alpha/Engine/Authoring/SpriteFiles.hpp>
#include <Alpha/Engine/Authoring/SpriteSlicer.hpp>

using namespace Alpha::Engine;
namespace tools = Alpha::Engine::Authoring;

struct Cell {
    int x{}, y{}, w{}, h{};
    bool operator==(const Cell&) const = default;
};
struct Clip {
    const char* texture;
    int width, height;
    struct Settings {
        int pivotX{}, pivotY{}, left{}, top{}, right{}, bottom{}, fps{12}, loop{};
        bool fits(Cell cell) const { return left + right < cell.w && top + bottom < cell.h; }
        bool operator==(const Settings&) const = default;
    } settings;
    const Cell* frames;
    unsigned count;
};

void checkLighting() {
    using Object = tools::SceneObject<tools::LevelFormat>;
    std::vector<Object> objects(4);
    auto& floor = objects[0];
    auto& sun = objects[1];
    auto& movable = objects[2];
    auto& wall = objects[3];
    for (auto& item : objects) {
        item.parts.spatial = true;
        item.width = item.height = 100;
        item.color = "#808080";
    }
    floor.selectRenderer("Primitive3D");
    floor.components.push_back({"Surface3D",{{"roughness",.75}}});
    sun.components.push_back({"Light3D",{{"color",0xff0000},{"baked",1}}});
    sun.components.push_back({"RenderMask",{{"bits",2}}});
    movable.selectRenderer("Primitive3D");
    movable.z = 200;
    movable.components.push_back({"RigidBody3D",{{"fixed",0}}});
    wall.selectRenderer("Primitive3D");
    wall.x = 500;

    tools::SceneLighting scene;
    MUST(scene.prepare(objects,1));
    CHECK(!scene.lights.active() && scene.surface(0).roughness == .75f);
    MUST(scene.prepare(objects));
    CHECK(scene.lights.active());
    auto shade = [&] { return scene.lights.shade(1, floor.placement().transform(),{0,0,5},scene.surface(0)); };
    const auto blocked = shade().tint(0x808080);
    movable.x = 200;
    MUST(scene.prepare(objects));
    CHECK(shade().tint(0x808080) > blocked);
    movable.x = 0;
    MUST(scene.bake(objects));
    CHECK(floor.bits("Surface3D","bakePZ",0) == 0xff0000);
    CHECK(wall.bits("Surface3D","baked",0) && !movable.bits("Surface3D","baked",0));
    CHECK(scene.surface(0).baked);
    MUST(scene.prepare(objects,1));
    CHECK(!scene.lights.active() && shade().tint(0x808080) > blocked);

    wall.components.push_back({"Spin",{}});
    MUST(scene.bake(objects));
    CHECK(!wall.bits("Surface3D","baked",0));
    MUST(scene.bake(objects,true));
    CHECK(!scene.surface(0).baked && floor.components.size() == 1);
    CHECK(floor.components.front().fields.size() == 1 && floor.components.front().fields.front().value == .75);
    CHECK(wall.components.size() == 1 && wall.components.front().type == "Spin");
    sun.components.front().fields[1].value = 0;
    CHECK_ERROR(scene.bake(objects));
    sun.components.front().fields[0].value = -1;
    CHECK_ERROR(scene.prepare(objects));
    CHECK(floor.components.front().fields.size() == 1);
}

int main() {
    checkLighting();
    CHECK(tools::AssetImport::model("car.FBX"));
    CHECK(tools::modelPath("models/car.obj"));
    CHECK(!tools::modelPath("models/../car.obj"));
    CHECK(!tools::materialPath("materials/../car.mat"));

    using Data = tools::SpriteData<Clip>;
    using Slicer = tools::SpriteSlicer<Data>;
    CHECK(!Slicer::grid(16, 8, {0, 0, 0, 8}));
    auto cells = Slicer::grid(16, 8, {0, 0, 8, 8});
    CHECK(cells && cells->size() == 2);
    Data sheet{"textures/tiles.png", 16, 8, {}, *cells};
    auto json = Data::encode(sheet.view());
    CHECK(json);
    auto data = Data::decode(*json);
    CHECK(data && data->frames == sheet.frames && data->settings == sheet.settings);
    CHECK(!Data::decode("{}"));

    std::string text = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
        {"id":"a","characterId":"p","sentences":["Hello"],"nextId":"b","options":[]},
        {"id":"b","characterId":"p","sentences":["Done"],"nextId":null,"options":[]}]})";
    tools::DialogueGraphData graph;
    CHECK(graph.load(text));
    auto edit = tools::TextEdit{text, [&](auto begin, auto end, auto bytes) {
        text.replace(begin, end - begin, bytes);
    }};
    CHECK(!graph.removeNode(edit, -1));
    CHECK(graph.removeNode(edit, 1));
    CHECK(graph.load(text) && !graph.broken && graph.nodes.size() == 1);
    CHECK(!graph.removeNode(edit, 0));

    tools::TrianglePicker inside{2, 2}, outside{9, 9};
    DrawCommand triangle{{{0,0},{10,0},{0,10},{0,10}},7};
    CHECK(inside.submit(triangle) && inside.hit == 6);
    CHECK(outside.submit(triangle) && outside.hit == -1);
    tools::PreviewTiles tiles;
    struct Area { int x, y, w, h; };
    CHECK(!tiles.begin(Area{0,0,0,10}));
    CHECK(tiles.begin(Area{0,0,10,10}) && tiles.submit(triangle));
    tiles.clear();
    CHECK(!tiles.active());
}
