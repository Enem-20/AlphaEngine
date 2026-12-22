#include "Check.hpp"
#include <Alpha/Engine/Authoring/AssetImport.hpp>
#include <Alpha/Engine/Authoring/DialogueGraphLocales.hpp>
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include <Alpha/Engine/Authoring/Origin.hpp>
#include <Alpha/Engine/Authoring/SceneBuild.hpp>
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

int main() {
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
