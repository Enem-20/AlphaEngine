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
#include <random>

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
    {
        auto legacy=MUST(Alpha::Json::Codec{}.parse(R"({"name":"Leaf","id":1,"role":"Cube",
            "x":0,"y":0,"z":0,"rx":0,"ry":0,"rz":0,"width":100,"height":100,"depth":100,
            "color":"#ffffff","components":[{"type":"Surface3D","fields":[{"name":"roughness","value":0.7}]}]})"));
        MUST(tools::SceneFiles::normalizeObject(legacy));
        MUST(tools::SceneFiles::normalizeObject(legacy));
        auto leaf=MUST(fromValue<Object>(legacy));
        CHECK(leaf.bits("Surface3D","alphaCutoff",999)==0);
        auto& fields=leaf.components.front().fields;
        CHECK(fields.size()==2 && fields.back().name=="alphaCutoff");
        fields.back().value=192;
        auto data=MUST(toValue(leaf));
        MUST(tools::SceneFiles::normalizeObject(data));
        std::vector<Object> loaded{MUST(fromValue<Object>(data))};
        MUST(scene.prepare(loaded));
        CHECK(scene.surface(0).alphaCutoff==192 && scene.surface(0).roughness==.7f);
        auto& cutoff=loaded.front().components.front().fields.back();
        for (auto bad:{-1.,256.,23.5}) {
            cutoff.value=bad;
            CHECK_ERROR(scene.prepare(loaded));
        }
    }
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

void checkDialogueLocales() {
    using Locales = tools::DialogueGraphLocales;
    using Path = std::filesystem::path;
    const auto folder = std::filesystem::temp_directory_path() /
                        ("alpha-dialogue-" + std::to_string(std::random_device{}()));
    CHECK(std::filesystem::create_directory(folder));
    const auto en = folder / "en.json", ru = folder / "ru.json";
    tools::DialogueProfile profile{.locales = {en, ru}};
    const std::string original = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
        {"id":"a","characterId":"p","sentences":["One","Two"],"options":[
            {"text":"Yes","id":"b"},{"text":"No","action":"end"}]},
        {"id":"b","characterId":"p","sentences":["End"],"options":[]}]})";
    const std::string translated = R"({"characters":[{"id":"p","name":"P"}],"nodes":[
        {"id":"a","characterId":"p","sentences":["Раз","Два"],"options":[
            {"text":"Да","id":"b"},{"text":"Нет","action":"end"}]},
        {"id":"b","characterId":"p","sentences":["Конец"],"options":[]}]})";
    MUST(writeDocumentFile(en, original));
    MUST(writeDocumentFile(ru, translated));
    Locales history;
    auto save = [&](const std::string& before, const std::string& after, unsigned prior, unsigned revision) {
        return Locales::save(profile, {{en, {before, after, history, revision, prior}}},
                             [](const Path&, const std::string& text) { return text; },
                             [](const Path&, std::string) {});
    };

    // Insert a node before b and append a reply to a before saving either edit.
    tools::DialogueGraphData graph;
    auto draft = original;
    auto replace = tools::TextEdit{draft, [&](auto begin, auto end, auto bytes) {
        draft.replace(begin, end - begin, bytes);
    }};
    CHECK(graph.load(draft));
    auto node = graph.newNode(0, "b");
    CHECK(node);
    draft.insert(graph.nodes.back().range.end, node->item);
    graph.connect(replace, graph.nodes[0].outputs[0], node->name, false);
    CHECK(graph.load(draft) && graph.addNode(replace, 0, true));
    MUST(save(original, draft, 1, 3));
    CHECK(graph.load(MUST(readDocumentFile(ru))) && !graph.broken);
    const auto& replies = graph.nodes[0].outputs;
    CHECK(replies.size() == 3 && replies[0].target == node->name && replies[0].label.text == "Да");
    CHECK(replies[1].label.text == "Нет" && replies[1].action == "end" && replies[2].label.text == "New answer");
    MUST(save(draft, original, 3, 1));
    const auto baseline = MUST(readDocumentFile(ru));

    // Removing only a reply must still preserve the translated payload for Undo.
    draft = original;
    CHECK(graph.load(draft));
    graph.removeChoice(replace, graph.nodes.front());
    MUST(save(original, draft, 1, 4));
    auto removed = MUST(readDocumentFile(ru));
    CHECK(!removed.contains("Нет"));
    auto external = removed;
    external.replace(external.find("Да"), std::string_view("Да").size(), "Конечно");
    MUST(writeDocumentFile(ru, external));
    CHECK_ERROR(save(draft, original, 4, 1));
    CHECK(MUST(readDocumentFile(en)) == draft && MUST(readDocumentFile(ru)) == external);
    MUST(writeDocumentFile(ru, removed));
    MUST(save(draft, original, 4, 1));
    CHECK(MUST(readDocumentFile(ru)) == baseline);

    draft = original;
    draft.erase(draft.find("\"One\","), 6);
    MUST(save(original, draft, 1, 5));
    CHECK(graph.load(MUST(readDocumentFile(ru))) && graph.nodes[0].lines.size() == 1 &&
          graph.nodes[0].lines[0].text == "Два");
    MUST(save(draft, original, 5, 1));
    CHECK(MUST(readDocumentFile(ru)) == baseline);

    // Identical final shapes can still leave different lines in each language.
    MUST(writeDocumentFile(ru, translated));
    auto other = translated;
    const std::string second = ",\"Два\"";
    other.erase(other.find(second), second.size());
    Locales otherHistory;
    auto conflict = Locales::save(profile, {{en, {original, draft, history, 8, 1}},
                                           {ru, {translated, other, otherHistory, 2, 1}}},
                                  [](const Path&, const std::string& text) { return text; },
                                  [](const Path&, std::string) {});
    CHECK_ERROR(conflict);
    CHECK(MUST(readDocumentFile(ru)) == translated && MUST(readDocumentFile(en)) == original);

    // Undo just the deletion, leaving an earlier edit in a different node.
    auto retained = original;
    retained.replace(retained.find("End"), 3, "Finish");
    draft = retained;
    draft.erase(draft.find("\"One\","), 6);
    MUST(save(original, draft, 1, 10));
    CHECK(!MUST(readDocumentFile(ru)).contains("Раз"));
    MUST(save(draft, retained, 10, 9));
    CHECK(MUST(readDocumentFile(ru)) == translated && MUST(readDocumentFile(en)) == retained);

    // Identical source replies may have different translations. Never guess which was removed.
    auto ambiguous = original;
    const std::string no = R"({"text":"No","action":"end"})";
    ambiguous.insert(ambiguous.find(no), no + ",");
    auto localized = translated;
    localized.insert(localized.find(R"({"text":"Нет")"), R"({"text":"Не надо","action":"end"},)");
    MUST(writeDocumentFile(en, ambiguous));
    MUST(writeDocumentFile(ru, localized));
    CHECK_ERROR(save(ambiguous, original, 6, 7));
    CHECK(MUST(readDocumentFile(en)) == ambiguous && MUST(readDocumentFile(ru)) == localized);
    std::filesystem::remove_all(folder);
}

int main() {
    checkDialogueLocales();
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
