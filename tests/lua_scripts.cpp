#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

#include <filesystem>
#include <vector>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {

constexpr float dt = 1.f / 64;

struct ReloadCounter {
    static constexpr auto type = "ReloadCounter";
    int value{};
};

void pinnedSource(Runtime& game, const fs::path& root) {
    constexpr auto path = "stats/Pinned.lua";
    constexpr auto deployed = "function Update() self.setPosition(7,0,0) end";
    constexpr auto changed = "function Update() self.setPosition(42,0,0) end";
    MUST(writeDocumentFile(root / path, deployed));
    MUST(game.clearLuaBehaviourSources(true));
    auto spawn = [&] {
        auto* object = MUST(game.createObject("pinned"));
        MUST(object->addBehaviour("Lua", path));
        return object;
    };
    std::vector<GameObject*> owners;
    for (int i = 0; i < 32; ++i) owners.push_back(spawn());
    MUST(game.tick(dt));
    // Simulate deployment of Lua assets as a side effect of a shader build.
    MUST(writeDocumentFile(root / path, changed));
    MUST(game.invalidateResource(path));
    MUST(game.tick(dt));
    for (auto* owner : owners) {
        CHECK(owner->transform().position.x == 7);
        MUST(game.destroyObject(owner->id()));
    }
    // Pinning survives a scene transition with no live script instances.
    auto* next = spawn();
    MUST(game.tick(dt));
    CHECK(next->transform().position.x == 7);
    CHECK_ERROR(game.reloadLuaBehaviour(path, "function Update() error('rejected') end", dt));
    MUST(game.invalidateResource(path));
    MUST(game.tick(dt));
    CHECK(next->transform().position.x == 7);
    MUST(game.clearLuaBehaviourSources());
    MUST(game.tick(dt));
    CHECK(next->transform().position.x == 42);
    MUST(writeDocumentFile(root / path, deployed));
    MUST(game.invalidateResource(path));
    MUST(game.tick(dt));
    CHECK(next->transform().position.x == 7);
    MUST(game.destroyObject(next->id()));
}

void liveSource(Runtime& game, const fs::path& root) {
    constexpr auto path = "stats/Preview.lua";
    constexpr auto initial = R"(
        local s, t = self.state, self.getComponent("Transform")
        function Update()
            s.n = (s.n or 0) + 1
            t.position.x, t.position.y = s.n, t.position.y + 1
        end
    )";
    MUST(writeDocumentFile(root / path, initial));
    CHECK_ERROR(game.reloadLuaBehaviour("../bad.lua", initial, dt));
    CHECK_ERROR(game.reloadLuaBehaviour(path, "function Update(", dt));
    CHECK(MUST(game.reloadLuaBehaviour(path, initial, dt)) == 0);
    auto spawn = [&](const char* name) {
        auto* owner = MUST(game.createObject(name));
        MUST(owner->addComponent(ReloadCounter{}));
        MUST(owner->addBehaviour("Lua", path));
        return owner;
    };
    auto* first = spawn("first");
    MUST(first->addBehaviour("Lua", path));
    auto* last = spawn("last");
    MUST(game.tick(dt));
    auto check = [&](int n, int updates) {
        CHECK(first->transform().position.x == n && last->transform().position.x == n);
        CHECK(first->transform().position.y == updates * 2 && last->transform().position.y == updates);
    };
    check(1, 1);
    auto bad = game.reloadLuaBehaviour(path, R"(
        self.state.n = -99
        self.setPosition(99, 0, 0)
        function Update()
            local counter = self.getComponent("ReloadCounter")
            if counter then counter.value = 99 end
            if self.name == "last" then error("late rejection") end
        end
    )", dt);
    CHECK(!bad && bad.error().contains("late rejection"));
    check(1, 1);
    CHECK(first->getComponent<ReloadCounter>()->value == 0 && last->getComponent<ReloadCounter>()->value == 0);
    MUST(game.tick(dt));
    check(2, 2);
    auto accepted = MUST(game.reloadLuaBehaviour(path, R"(
        local s, t = self.state, self.getComponent("Transform")
        function Update(dt)
            assert(dt == 1/64)
            s.n = (s.n or 0) + 10
            t.position.x, t.position.y = s.n, t.position.y + 2
            local counter = self.getComponent("ReloadCounter")
            if counter then counter.value = counter.value + 1 end
        end
    )", dt));
    CHECK(accepted == 3);
    check(12, 4);
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(first->getComponent<ReloadCounter>()->value == 2 && last->getComponent<ReloadCounter>()->value == 1);
#endif
    MUST(game.invalidateResource(path));
    auto* next = spawn("new");
    MUST(game.tick(dt));
    check(12, 4); // The transaction already simulated these instances for this tick.
    CHECK(next->transform().position.x == 10);
    MUST(game.tick(dt));
    check(22, 6);
    MUST(game.clearLuaBehaviourSources());
    MUST(game.tick(dt));
    check(23, 7); // Back to the deployed file, preserving self.state.
    for (auto* object : {first, last, next}) MUST(game.destroyObject(object->id()));
}

void scriptComponent(Runtime& game, const fs::path& root) {
    const auto source = root / "stats" / "Health.lua";
    MUST(writeDocumentFile(source, R"(
        local state = self.state
        state.hp = state.hp or 100
        local function privateDamage(n) state.hp = state.hp - n end
        multiplier = 1
        function damage(n) privateDamage(n * multiplier) end
        function read() return state.hp, 1 end
    )"));
    MUST(writeDocumentFile(root / "Player.lua", R"(
        local health, read
        local state = self.state
        function Awake()
            health = assert(self.getComponent("Health"))
            read = health.read
            assert(rawequal(health, self:getComponent("Health")))
            assert(health.privateDamage == nil and health.state == nil)
            assert(health.multiplier == 1 and multiplier == nil)
            health.multiplier = 5
            health.damage(3)
            assert(health.read() == 85 and state.hp == nil)
            state.ticks = 0
        end
        function Update()
            health = health or assert(self.getComponent("Health"))
            state.ticks = state.ticks + 1
            local hp, version = (read or health.read)()
            self.setPosition(hp, version, state.ticks)
        end
    )"));
    auto* player = MUST(game.createObject("player"));
    const auto id = player->id();
    MUST(player->addBehaviour("Lua", "Player.lua"));
    MUST(player->addBehaviour("Lua", "stats/Health.lua"));
    const auto check = [&](int version, int ticks) {
        const auto p = player->transform().position;
        CHECK(p.x == 85 && p.y == version && p.z == ticks);
    };
    MUST(game.tick(dt));
    check(1, 1);

    MUST(writeDocumentFile(source, R"(
        local state = self.state
        function read() return state.hp, 2 end
    )"));
    test::edited(game, "stats/Health.lua");
    MUST(game.tick(dt));
    MUST(game.tick(dt));
    check(2, 3);
    MUST(writeDocumentFile(source, R"(
        self.state.hp = -1
        function read() return self.state.hp, 3 end
        error("reject Health edit")
    )"));
    test::edited(game, "stats/Health.lua");
    auto rejected = game.tick(dt);
    CHECK(!rejected && rejected.error().find("reject Health edit") != std::string::npos);
    MUST(game.tick(dt));
    check(2, 5);

    MUST(writeDocumentFile(source, R"(
        function read() return self.state.hp, 4 end
    )"));
    test::edited(game, "stats/Health.lua");
    MUST(game.tick(dt));
    MUST(game.tick(dt));
    check(4, 7);
    const auto saved = MUST(game.serializeGame());
    MUST(game.tick(dt));
    check(4, 8);
    MUST(game.deserializeGame(saved));
    player = game.findObject(id);
    CHECK(player);
    check(4, 7);
    MUST(game.tick(dt));
    check(4, 8);
    MUST(game.destroyObject(id));
}

void changeAttachments(Runtime& game, const fs::path& root) {
    MUST(writeDocumentFile(root / "Token.lua", R"(
        local value = 0
        function nextValue() value = value + 1 return value end
    )"));
    MUST(writeDocumentFile(root / "Observer.lua", R"(
        local previous
        function Update()
            local token = self.getComponent("Token")
            if token then
                previous = token
                self.setPosition(token.nextValue(), 0, 0)
            else
                if previous then
                    local ok, value = pcall(function() return previous.nextValue() end)
                    assert(not ok or value == nil)
                end
                self.setPosition(-1, 0, 0)
            end
        end
    )"));
    auto* unit = MUST(game.createObject("observer"));
    MUST(unit->addBehaviour("Lua", "Observer.lua"));
    const auto expect = [&](int value) {
        MUST(game.tick(dt));
        CHECK(unit->transform().position.x == value);
    };
    expect(-1);
    const auto handle = MUST(unit->addBehaviour("Lua", "Token.lua"));
    expect(1);
    expect(2);
    MUST(unit->removeBehaviour(handle));
    expect(-1);
    MUST(unit->addBehaviour("Lua", "Token.lua"));
    expect(1);
    MUST(game.destroyObject(unit->id()));
}

void namedComponents(Runtime& game, const fs::path& root) {
    MUST(writeDocumentFile(root / "Token.lua", "function value() return 2 end"));
    MUST(writeDocumentFile(root / "stats" / "Token.lua", "function value() return 5 end"));
    MUST(writeDocumentFile(root / "Select.lua", R"(
        function Update()
            local a = self.getComponent("Token.lua")
            local b = self.getComponent("stats/Token.lua")
            local short = self.getComponent("Token")
            assert(a and not a.self and not a._G and not a.Awake)
            self.setPosition(a:value(), b and b.value() or 0, short and short.value() or 0)
        end
    )"));
    auto* obj = MUST(game.createObject("duplicate names"));
    MUST(obj->addBehaviour("Lua", "Select.lua"));
    MUST(obj->addBehaviour("Lua", "Token.lua"));
    auto second = MUST(obj->addBehaviour("Lua", "stats/Token.lua"));
    MUST(obj->setEnabled(second, false));
    MUST(game.tick(dt));
    const auto& p = obj->transform().position;
    CHECK(p.x == 2 && p.y == 0 && p.z == 2);
    MUST(obj->setEnabled(second, true));
    MUST(game.tick(dt));
    CHECK(p.x == 2 && p.y == 5 && p.z == 0);
    MUST(obj->removeBehaviour(second));
    MUST(game.tick(dt));
    CHECK(p.z == 2);
    MUST(game.destroyObject(obj->id()));
}

void pooledSnapshots(Runtime& game, const fs::path& root, const char* library) {
    MUST(writeDocumentFile(root / "Shared.lua", R"(
        local state = self.state
        state.total = state.total or self.id
        function increment() state.total = state.total + 1 return state.total end
    )"));
    MUST(writeDocumentFile(root / "Read.lua", R"(
        local component = assert(self.getComponent("Shared"))
        package.preload.example = function() return {owner = self.id} end
        local module = require("example")
        assert(module == require("example") and module.owner == self.id)
        function Update()
            assert(module.owner == self.id)
            self.setPosition(component.increment(), self.id, 0)
        end
    )"));
    std::vector<std::uint64_t> ids;
    for (int i = 0; i < 128; ++i) {
        auto* obj = MUST(game.createObject("snapshot"));
        ids.push_back(obj->id());
        MUST(obj->addBehaviour("Lua", "Read.lua"));
        MUST(obj->addBehaviour("Lua", "Shared.lua"));
    }
    for (int step = 1; step <= 5; ++step) {
        MUST(game.tick(dt));
        for (auto id : ids) {
            const auto p = game.findObject(id)->transform().position;
            CHECK(p.x == id + step && p.y == id);
        }
        if (step == 2) MUST(game.loadModule(library));
        else MUST(game.deserializeGame(MUST(game.serializeGame())));
    }
    for (auto id : ids) MUST(game.destroyObject(id));
}

void isolation(Runtime& game, const fs::path& root) {
    MUST(writeDocumentFile(root / "Identity.lua", R"(
        assert(owner == nil and _G.owner == nil and math.owner == nil)
        owner = self.id
        math.owner = owner
        function read()
            assert(_G.owner == self.id and math.owner == self.id)
            assert(self.state.count == nil)
            return owner
        end
    )"));
    MUST(writeDocumentFile(root / "Counter.lua", R"(
        assert(owner == nil and _G.owner == nil and math.owner == nil)
        _G.owner = -self.id
        math.owner = owner
        self.state.count = 0
        local peer
        function Start() peer = assert(self.getComponent("Identity")) end
        function Update()
            assert(owner == -self.id and math.owner == owner)
            self.state.count = self.state.count + 1
            self.setPosition(peer.read(), self.state.count, owner)
        end
    )"));
    std::vector<GameObject*> units;
    for (int i = 0; i < 2048; ++i) {
        auto* unit = MUST(game.createObject("unit"));
        MUST(unit->addBehaviour("Lua", "Identity.lua"));
        MUST(unit->addBehaviour("Lua", "Counter.lua"));
        units.push_back(unit);
    }
    for (int frame = 1; frame <= 8; ++frame) {
        MUST(game.tick(dt));
        for (std::size_t i = 0; i < units.size(); ++i) {
            auto*& unit = units[i];
            if (!unit) continue;
            const auto id = static_cast<float>(unit->id());
            const auto p = unit->transform().position;
            CHECK(p.x == id && p.y == frame && p.z == -id);
            if (frame == 3 && i % 3 == 0) {
                MUST(game.destroyObject(unit->id()));
                unit = nullptr;
            }
        }
    }
}

}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    std::error_code error;
    const auto root = fs::current_path(error) / "lua-scripts-data";
    CHECK(!error);
    fs::create_directories(root / "stats", error);
    CHECK(!error);
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    MUST(game.loadModule(argv[1]));
    MUST(game.loadModule(argv[2]));
    pinnedSource(game, root);
    liveSource(game, root);
    scriptComponent(game, root);
    changeAttachments(game, root);
    namedComponents(game, root);
    pooledSnapshots(game, root, argv[2]);
    isolation(game, root);
}
