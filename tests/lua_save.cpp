#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <fstream>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    CHECK(argc == 3);
    std::error_code error;
    const auto root = fs::current_path(error) / "lua-save-data";
    CHECK(!error);
    fs::create_directories(root, error);
    CHECK(!error);
    const auto slot = root / "slot.sav";
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    MUST(game.loadModule(argv[1]));
    MUST(game.loadModule(argv[2]));
    const auto write = [&](const char* text) {
        std::ofstream file(root / "state.lua");
        file << text;
        file.close();
        CHECK(file.good());
        test::edited(game, "state.lua");
    };
    const auto source = R"(
        local s = self.state
        self.setPosition(-10, -10, -10)
        function Awake()
            s.awake = (s.awake or 0) + 1
            s.loop = s
            local data = {elapsed = 0, flag = false, ["a\0b"] = "x\0y"}
            s.graph = {[-1.5] = data, alias = data}
        end
        function OnEnable() s.enabled = (s.enabled or 0) + 1 end
        function Start() s.started = (s.started or 0) + 1 end
        function Update(dt)
            local data = s.graph[-1.5]
            assert(s == s.loop and data == s.graph.alias)
            assert(data.flag == false and data["a\0b"] == "x\0y")
            data.elapsed = data.elapsed + dt
            self.setPosition(data.elapsed, s.awake, s.started)
            self.setScale(s.enabled, 1, 1)
        end
    )";
    write(source);
    auto* first = MUST(game.createObject("active"));
    auto* second = MUST(game.createObject("paused"));
    const auto a = first->id(), b = second->id();
    MUST(first->addBehaviour("Lua", "state.lua"));
    const auto handle = MUST(second->addBehaviour("Lua", "state.lua"));
    MUST(game.tick(0.25f));
    MUST(second->setEnabled(handle, false));
    MUST(game.tick(0.25f));
    MUST(game.saveGame(slot));
    MUST(game.tick(1.f));
    auto corrupt = MUST(game.serializeGame());
    const auto tag = corrupt.rfind("LST1{");
    CHECK(tag != std::string::npos);
    corrupt[tag + 4] = '!';
    CHECK_ERROR(game.deserializeGame(corrupt));
    CHECK(game.findObject(a) == first && game.findObject(b) == second);
    write("function Update(");
    CHECK_ERROR(game.loadGame(slot));
    CHECK(game.findObject(a) == first && first->transform().position.x == 1.5f);

    write(source);
#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
    const auto json = root / "state.json";
    MUST(game.saveGame(json));
    CHECK(MUST(readDocumentFile(json)).find("\"$luaBytes\"") != std::string::npos);
    MUST(game.loadGame(json));
    MUST(game.tick(0.25f));
    CHECK(game.findObject(a)->transform().position.x == 1.75f);
    CHECK(game.findObject(b)->transform().position.x == 0.25f);
#endif
    MUST(game.loadGame(slot));
    auto* active = game.findObject(a);
    auto* paused = game.findObject(b);
    CHECK(active && paused);
    const auto& live = active->transform();
    const auto& stopped = paused->transform();
    CHECK(live.position.x == 0.5f && stopped.position.x == 0.25f);
    MUST(game.tick(0.25f));
    CHECK(live.position.x == 0.75f && live.position.y == 1 && live.position.z == 1 && live.scale.x == 1);
    CHECK(stopped.position.x == 0.25f);
    MUST(paused->setEnabled(handle, true));
    MUST(game.tick(0.25f));
    CHECK(stopped.position.x == 0.5f && stopped.position.z == 1 && stopped.scale.x == 2);

    write("function Update() self.state.graph.alias.elapsed = 99 error('bad edit') end");
    CHECK_ERROR(game.tick(0.25f));
    CHECK(live.position.x == 1.25f && stopped.position.x == 0.75f);
    write("local d = self.state.graph.alias\n"
          "function Update() self.setPosition(2 * d.elapsed, 0, 0) end");
    MUST(game.tick(0.25f));
    CHECK(live.position.x == 2.5f && stopped.position.x == 1.5f);
#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
    write(R"(
        function Start()
            self.state = {stats = {score = 41.25}, name = "hero", alive = true}
        end
        function Update()
            local s = self.state
            assert(s.name == "hero" and s.alive)
            self.setPosition(s.stats.score + 1, 0, 0)
        end
    )");
    MUST(game.tick(0.25f));
    MUST(game.saveGame(json));
    auto text = MUST(readDocumentFile(json));
    CHECK(text.find("\"stats\"") != std::string::npos);
    CHECK(text.find("\"score\"") != std::string::npos);
    CHECK(text.find("$luaBytes") == std::string::npos);
    const auto score = text.find("41.25");
    CHECK(score != std::string::npos);
    text.replace(score, 5, "17");
    MUST(writeDocumentFile(json, text));
    MUST(game.loadGame(json));
    MUST(game.tick(0.25f));
    CHECK(game.findObject(a)->transform().position.x == 18);

    write(R"(
        function Start() self.state = {["$luaBytes"] = "user data"} end
        function Update(dt)
            assert(self.state["$luaBytes"] == "user data")
            self.setPosition(dt, 0, 0)
        end
    )");
    MUST(game.tick(0.25f));
    MUST(game.saveGame(json));
    MUST(game.loadGame(json));
    MUST(game.tick(0.5f));
    CHECK(game.findObject(a)->transform().position.x == 0.5f);
#endif
    write("function Update() self.state.unsupported = function() end end");
    MUST(game.tick(0.25f));
    CHECK_ERROR(game.saveGame(root / "invalid.sav"));
    MUST(game.tick(0.25f));
}
