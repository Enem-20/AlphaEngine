#include "Check.hpp"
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

int main(int argc, char** argv) {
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
