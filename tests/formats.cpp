#include "Check.hpp"
#include <Alpha/Contracts/Material.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <limits>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

struct Stats {
    static constexpr auto type = "Game.Stats.v1";
    std::string name;
    int hp;
    std::vector<std::string> items;
    std::map<std::string, float> modifiers;
    bool operator==(const Stats&) const = default;
};

struct Many {
    static constexpr auto type = "Game.Many.v1";
    int a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p;
    Stats tail;
    bool operator==(const Many&) const = default;
};

void unorderedScene() {
    using Alpha::Json::Array;
    using Fields = Alpha::Json::Object;
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto first = MUST(game.createObject("first"))->id();
    auto gap = MUST(game.createObject("gap"))->id();
    auto last = MUST(game.createObject("last"))->id();
    MUST(game.destroyObject(gap));
    auto document = MUST(decodeDocument(MUST(game.serializeGame("json")), "json"));
    auto& scene = std::get<Fields>(std::get<Fields>(document.data).at("scene").data);
    auto& objects = std::get<Array>(scene.at("objects").data);
    std::swap(objects.front(), objects.back());
    MUST(game.deserializeGame(MUST(encodeDocument(document, "json")), "json"));
    CHECK(game.findObject(first) && game.findObject(first)->name() == "first");
    CHECK(game.findObject(last) && game.findObject(last)->name() == "last");
    CHECK(!game.findObject(gap));
    objects.back() = objects.front();
    CHECK_ERROR(game.deserializeGame(MUST(encodeDocument(document, "json")), "json"));
    CHECK(game.findObject(first) && game.findObject(last));
}

void legacyMaterials() {
    using Alpha::Json::Array;
    using Fields = Alpha::Json::Object;
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* actor = MUST(game.createObject("material"));
    const auto id = actor->id();
    Material material{.texture = "tiles", .g = .5f, .shader = "lit", .components = {"normal"}};
    material.parameters.push_back({.name = "gain", .numbers = {.25f}});
    MUST(actor->addComponent(material));

    auto document = MUST(decodeDocument(MUST(game.serializeGame("json")), "json"));
    auto& scene = std::get<Fields>(std::get<Fields>(document.data).at("scene").data);
    auto& entity = std::get<Fields>(std::get<Array>(scene.at("objects").data).front().data);
    auto& record = std::get<Fields>(std::get<Array>(entity.at("components").data).front().data);
    auto& data = std::get<Fields>(record.at("data").data);
    auto restore = [&] {
        MUST(game.deserializeGame(MUST(encodeDocument(document, "json")), "json"));
        auto* object = game.findObject(id);
        CHECK(object);
        auto* restored = object->getComponent<Material>();
        CHECK(restored && restored->texture == "tiles" && restored->g == .5f);
        CHECK(restored->variants.empty() && !restored->state);
        return *restored;
    };
    // Each earlier schema omits another group of fields.
    data.erase("state");
    data.erase("variants");
    std::get<Fields>(std::get<Array>(data.at("parameters").data).front().data).erase("rows");
    auto v32 = restore();
    CHECK(v32.parameters == material.parameters);
    data.erase("parameters");
    auto v28 = restore();
    CHECK(v28.parameters.empty() && v28.shader == "lit" && v28.components == material.components);
    data.erase("components");
    data.erase("shader");
    auto v24 = restore();
    CHECK(v24.shader.empty() && v24.components.empty());
}

int main(int argc, char** argv) {
    unorderedScene();
    legacyMaterials();
    CHECK(argc == 2);
    std::error_code error;
    const auto root = fs::current_path(error) / "format-tests";
    CHECK(!error);
    const Stats stats{"Соня", 87, {"coin", "key"}, {{"damage", 1.5f}}};
    Many many{};
    many.tail = stats;
    auto json = MUST(serialize(many, "json"));
    CHECK(json.contains("\"hp\":87") && json.contains("\"tail\":{") && !json.contains("Game.Many"));
    CHECK(MUST(deserialize<Many>(json, "JSON")) == many);
    auto cbor = MUST(serialize(many, "cbor"));
    CHECK(MUST(decodeDocument(cbor, "cbor")) == MUST(decodeDocument(json, "json")));
    CHECK(MUST(deserialize<Many>(cbor, ".CBOR")) == many);
    CHECK_ERROR(deserialize<Stats>("{}", "json"));
    CHECK_ERROR(decodeDocument(R"({"hp":4,"hp":8})", "json"));
    CHECK_ERROR(decodeDocument(cbor, "yaml"));
    CHECK_ERROR(saveFile(root / "file.unknown", many));
    CHECK_ERROR(registerFormat("json", makeFormat(Alpha::Json::Codec{})));
    CHECK_ERROR(registerFormat("asav", makeFormat(Alpha::Json::Codec{})));
    CHECK_ERROR(registerFormat("bad", {}));
    CHECK_ERROR(serialize(Value(std::numeric_limits<double>::infinity())));
    auto broken = MUST(serialize(Value(false)));
    broken.back() = '?';
    CHECK_ERROR(deserialize<Value>(broken));

    MUST(registerFormat(".game", {
        [](const Value& tree) -> Result<std::string> {
            auto bytes = encodeDocument(tree, "cbor");
            if (!bytes) return bytes;
            return "TEST" + std::move(*bytes);
        },
        [](std::string_view bytes) -> Result<Value> {
            if (!bytes.starts_with("TEST")) return fail("Invalid game file");
            return decodeDocument(bytes.substr(4), "cbor");
        }
    }));
    CHECK_ERROR(decodeDocument(cbor, "game"));
    CHECK_ERROR(decodeDocument("TEST", "game"));
    auto runtime = MUST(Runtime::create({.workers = 3, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    auto* player = MUST(runtime.createObject("Player"));
    MUST(player->addComponent(many));
    const auto id = player->id();
    MUST(player->addBehaviour("Walker", "walking"));
    MUST(runtime.tick(1));
    MUST(runtime.tick(1));
    const auto checkpoint = MUST(runtime.serializeGame());

    for (const auto* suffix : {".json", ".CBOR", ".game", ".asav"}) {
        const auto plain = root / ("stats" + std::string(suffix));
        MUST(saveFile(plain, stats));
        CHECK(MUST(loadFile<Stats>(plain)) == stats);
        const auto tree = MUST(toValue(stats));
        const auto dynamic = root / ("tree" + std::string(suffix));
        MUST(saveFile(dynamic, tree));
        CHECK(MUST(loadFile<Value>(dynamic)) == tree);

        const auto scene = root / ("scene" + std::string(suffix));
        auto pending = runtime.saveGameAsync(scene, stats);
        MUST(runtime.tick(1));
        MUST(pending.get());
        Stats loaded;
        MUST(runtime.loadGame(scene, loaded));
        CHECK(loaded == stats);
        CHECK(MUST(runtime.serializeGame()) == checkpoint);
        CHECK(*runtime.findObject(id)->getComponent<Many>() == many);
        MUST(runtime.tick(1));
        CHECK(runtime.findObject(id)->transform().position.x == 3);
        MUST(runtime.deserializeGame(checkpoint));
    }
    CHECK(MUST(readDocumentFile(root / "stats.game")).starts_with("TEST"));
    CHECK(MUST(readDocumentFile(root / "stats.json")) == MUST(serialize(stats, "json")));
    CHECK(MUST(readDocumentFile(root / "stats.CBOR")) == MUST(serialize(stats, "cbor")));
    const auto scene = MUST(runtime.serializeGame("json"));
    CHECK(scene.contains("\"steps\":[\"walking\",\"walking\"]"));
    auto modified = scene;
    const auto hp = modified.find("\"hp\":87");
    CHECK(hp != std::string::npos);
    modified.replace(hp + 5, 2, "12");
    MUST(runtime.deserializeGame(modified, "json"));
    auto* restored = runtime.findObject(id);
    CHECK(restored->getComponent<Many>()->tail.hp == 12);
    modified.replace(hp + 5, 2, "false");
    CHECK_ERROR(runtime.deserializeGame(modified, "json"));
    CHECK_ERROR(runtime.deserializeGame(cbor, "cbor"));
    CHECK(runtime.findObject(id) == restored);
    MUST(unregisterFormat("GAME"));
    CHECK_ERROR(unregisterFormat("json"));
    CHECK_ERROR(unregisterFormat("game"));
    CHECK_ERROR(runtime.saveGame(root / "stats.game"));
}
