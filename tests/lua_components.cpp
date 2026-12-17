#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include "AlphaComponents.hpp"
#include <filesystem>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    CHECK(argc == 4);
    const auto root = fs::current_path() / "lua-component-data";
    std::error_code error;
    fs::create_directories(root / "components", error);
    CHECK(!error);
    for (auto file : {"Health.lua", "Armor.lua", "Controller.lua"}) {
        auto path = std::string_view(file) == "Controller.lua" ? root : root / "components";
        fs::copy_file(fs::path(argv[3]) / path.lexically_relative(root) / file, path / file, fs::copy_options::overwrite_existing, error);
        CHECK(!error);
    }
    auto game = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(game.loadModule(argv[1]));
    MUST(game.loadModule(argv[2]));
    std::vector<GameObject*> objects;
    for (int i = 0; i < 128; ++i) {
        auto* unit = MUST(game.createObject("Player"));
        MUST(unit->addBehaviour("Lua", "Controller.lua"));
        objects.push_back(unit);
    }
    auto* npc = MUST(game.createObject("NPC"));
    auto* direct = MUST(npc->addComponent<Health>());
    MUST(game.tick(.01f));
    CHECK(direct->current == 101 && direct->maximum == 101);
    for (auto* object : objects) {
        auto* hp = object->getComponent<Health>();
        CHECK(hp && hp->current == 76 && hp->maximum == 101);
        CHECK(!object->getComponent<Armor>());
        auto* rect = object->getComponent<Rectangle>();
        CHECK(rect && rect->width == 52);
    }
    auto player = objects.front()->id();
    auto bytes = MUST(game.serializeGame());
    MUST(game.deserializeGame(bytes));
    auto* hero = game.findObject(player);
    auto* hp = hero->getComponent<Health>();
    CHECK(hp && hp->current == 76);
    const auto path = root / "components/Health.lua";
    MUST(writeDocumentFile(path, R"(
        local H = {current=100, maximum=100, alive=true, label="hero", regen=3}
        function H:Update()
            self.current = self.current + self.regen
            self.regen = self.regen + 1
            if self:hasComponent("Rectangle") then
                self:getComponent("Rectangle").height = self.regen
            end
        end
        return H
    )"));
    MUST(game.invalidateResource("components/Health.lua"));
    MUST(game.tick(.01f));
    CHECK(hp->current == 79 && hp->maximum == 101 && hero->getComponent<Rectangle>()->height == 4);
    for (const auto* format : {"json", "cbor"}) {
        auto document = MUST(game.serializeGame(format));
        MUST(game.deserializeGame(document, format));
        auto* restored = game.findObject(player)->getComponent<Health>();
        CHECK(restored && restored->current == 79 && restored->maximum == 101);
    }
    auto patched = MUST(game.serializeGame());
    MUST(game.deserializeGame(patched));
    hero = game.findObject(player);
    hp = hero->getComponent<Health>();
    MUST(writeDocumentFile(path, "return {current = false}"));
    MUST(game.invalidateResource("components/Health.lua"));
    CHECK_ERROR(game.tick(.01f));
    CHECK(hp->current == 83 && hp->maximum == 101);
    MUST(writeDocumentFile(path, R"(
        local H = {current=100, maximum=100, alive=true, label="hero", regen=3}
        function H:Update()
            self.current = -1
            self.regen = 20
            error("bad component update")
        end
        return H
    )"));
    MUST(game.invalidateResource("components/Health.lua"));
    CHECK_ERROR(game.tick(.01f));
    CHECK(hp->current == 83);
    MUST(writeDocumentFile(root / "Fail.lua", R"(
        function Start()
            self:getComponent("Health").current = 0
            assert(self:addComponent("Armor"))
            assert(self:removeComponent("Health"))
            error("reject edits")
        end
    )"));
    MUST(hero->addBehaviour("Lua", "Fail.lua"));
    CHECK_ERROR(game.tick(.01f));
    CHECK(!hero->getComponent<Armor>() && hero->getComponent<Health>() == hp && hp->current == 88);
}
