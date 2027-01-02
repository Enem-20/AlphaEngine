#include "Check.hpp"
#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <thread>
#include <vector>

using namespace Alpha::Engine;

static const auto owner = std::this_thread::get_id();

struct Health {
    float current, maximum;

    void damage(float amount) {
        CHECK(std::this_thread::get_id() != owner);
        current -= amount;
    }
    bool isAlive() const { return current > 0; }
};

#if ALPHA_HAS_STATIC_REFLECTION
struct ParallelMath {
    static constexpr bool concurrentLuaCalls = true;
    static int twice(int value) noexcept { return value * 2; }
};

static_assert(detail::native::function<^^ParallelMath::twice>("twice").concurrency ==
              NativeConcurrency::Concurrent);
static_assert(detail::native::function<^^Health::damage>("damage").concurrency ==
              NativeConcurrency::Automatic);

struct NativeFields {
    NativeFields() = delete;
    int x, y;
    int* ignored;
};
static_assert([] {
    constexpr auto& fields = detail::native::functionTable<NativeFields>;
    constexpr auto type = detail::native::describe<NativeFields>("NativeFields");
    return fields.size() == 4 && type.functionCount == fields.size() && type.functions == fields.data() &&
           fields[0].score == fields[2].score && fields[1].score == fields[3].score;
}());
#endif

struct Profile {
    static constexpr auto type = "Test.Profile.v1";
    std::string name;
    std::uint8_t points{};
    void rename(const std::string& value) { name = value; }
};

namespace player {
struct Score {
    static constexpr auto type = "Player.Score.v1";
    int points;
    void add(int amount) { points += amount; }
};
}

namespace team {
struct Score {
    static constexpr auto type = "Rival.Score.v1";
    int points;
};
}

struct ExactScore {
    static constexpr auto type = "Score";
    int points;
};

static void checkComponentLookup(const std::filesystem::path& root, char** modules) {
    MUST(writeDocumentFile(root / "lookup.lua", R"(
        local get = self.getComponent
        local key = "Player.Score.v1"
        local saved = assert(get(key))
        local short = assert(get("Score"))
        local frame = 0
        function Update()
            frame = frame + 1
            assert(rawequal(get(key), self:getComponent(key)))
            if frame == 1 then
                assert(rawequal(saved, get("Player." .. "Score.v1")))
                assert(rawequal(short, get("Score")))
                assert(get("Health") == nil and get("Rival.Score.v1") == nil)
                assert(select("#", get("Health")) == 1 and get("Health") == nil)
                for i = 1, 64 do assert(get("unknown" .. i) == nil) end
                assert(not pcall(get, "") and not pcall(get, "Score\0junk"))
                assert(not pcall(get, 123) and not pcall(get, nil))
                assert(rawequal(saved, get(key)))
            elseif frame == 2 then
                assert(get("Health").current == 75 and short.points == 10)
                saved.points = 11
                assert(short.points == 11)
            elseif frame == 3 then
                assert(get("Score") == nil)
                assert(not pcall(function() return short.points end))
                assert(not pcall(function() short.points = 99 end))
                assert(saved.points == 11 and get("Rival.Score.v1").points == 30)
                saved:add(1)
            elseif frame == 4 then
                assert(short.points == 40 and get("Score").points == 40)
                assert(saved.points == 12 and get("Rival.Score.v1").points == 30)
            elseif frame == 5 then
                assert(get(key) == nil and not pcall(function() return saved.points end))
                assert(short.points == 30 and get("Score").points == 30)
                short.points = 31
            elseif frame == 6 then
                collectgarbage("collect")
                assert(get("Rival.Score.v1") == nil and get(key).points == 50)
                assert(saved.points == 50 and short.points == 50)
                saved:add(1)
            end
        end
    )"));
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    for (auto i : {1, 2}) MUST(game.loadModule(modules[i]));
    auto* unit = MUST(game.createObject("lookup"));
    auto* score = MUST(unit->addComponent(player::Score{10}));
    MUST(unit->addBehaviour("Lua", "lookup.lua"));
    MUST(game.tick(0.1f));
    auto* health = MUST(unit->addComponent(Health{75, 100}));
    MUST(game.tick(0.1f));
    CHECK(health->current == 75 && score->points == 11);
    auto* teamScore = MUST(unit->addComponent(team::Score{30}));
    MUST(game.tick(0.1f));
    CHECK(score->points == 12 && teamScore->points == 30);
    MUST(unit->addComponent(ExactScore{40}));
    MUST(game.tick(0.1f));
    MUST(unit->removeComponent<ExactScore>());
    MUST(unit->removeComponent<player::Score>());
    MUST(game.tick(0.1f));
    CHECK(teamScore->points == 31);
    MUST(unit->removeComponent<team::Score>());
    auto* replacement = MUST(unit->addComponent(player::Score{50}));
    MUST(game.tick(0.1f));
    CHECK(health->current == 75 && replacement->points == 51);
}

static void checkScriptInstance(const std::filesystem::path& root, char** modules) {
    const auto source = root / "driver.lua";
    MUST(writeDocumentFile(source, R"(
        local controller, actor
        local frame = 0
        function Update()
            frame = frame + 1
            if frame == 1 then
                controller = assert(self.getComponent("PlayerController"))
                assert(controller.Update == nil)
                controller.speed = 2
                actor = controller.actor()
            end
            assert(actor:value() == 3)
            if frame == 4 then
                assert(self.getComponent("PlayerController") == nil)
                assert(not pcall(function() controller.step(1) end))
                return
            end
            if frame == 3 then assert(controller.actor():value() == 6) end
            self.setPosition(0, 20, 0)
            local total = controller.step(1)
            local x, y = self.position()
            assert(total == x and y == 21)
        end
    )"));
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    for (auto i : {1, 2, 3}) MUST(game.loadModule(modules[i]));
    auto* unit = MUST(game.createObject("runner"));
    auto* rect = MUST(unit->addComponent(Rectangle{10, 10}));
    MUST(unit->addBehaviour("Lua", "driver.lua"));
    auto controller = MUST(unit->addBehaviour("PlayerController", "runner"));
    const auto check = [&](int steps, int width) {
        const auto& t = unit->transform();
        CHECK(t.position.x == steps && t.rotation.z == steps && rect->width == width);
    };
    MUST(game.tick(0.1f));
    check(2, 11);
    MUST(writeDocumentFile(source, R"(
        function Update()
            local player = assert(self.getComponent("PlayerController"))
            player.speed = 10
            assert(player:step(5) == 52)
            error("reject driver")
        end
    )"));
    test::edited(game, "driver.lua");
    auto rejected = game.tick(0.1f);
    CHECK(!rejected && rejected.error().find("reject driver") != std::string::npos);
    check(4, 12);
    MUST(game.loadModule(modules[4]));
    MUST(game.tick(0.1f));
    check(6, 13);
    MUST(unit->removeBehaviour(controller));
    MUST(game.tick(0.1f));
    check(6, 13);
    MUST(unit->addBehaviour("PlayerController", "runner"));
    MUST(game.tick(0.1f));
    check(2, 14);
}

static void checkRecovery(const std::filesystem::path& root, char** modules) {
    const auto path = root / "profile.lua";
    const auto source = R"(
        local profile = assert(self.getComponent("Test.Profile.v1"))
        local score = cpp.game.score
        local actor = cpp.game.Actor(3)
        function Update()
            assert(not pcall(function() profile.points = 256 end))
            assert(not pcall(function() profile.points = -1 end))
            assert(not pcall(function() profile.points = 0.25 end))
            assert(not pcall(function() profile.name = 42 end))
            assert(not pcall(score, false))
            assert(actor:value() == 3)
            if cpp.game then
                assert(not pcall(cpp.game.Actor.active, 5))
                profile:rename(cpp.game.label("a\0b"))
                profile.points = profile.points + score(1)
            else
                assert(not pcall(score, 1))
                profile.points = profile.points + 10
            end
        end
    )";
    MUST(writeDocumentFile(path, source));
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    for (auto i : {1, 2, 3}) MUST(game.loadModule(modules[i]));
    auto* unit = MUST(game.createObject("profile"));
    auto* profile = MUST(unit->addComponent(Profile{"start", 0}));
    MUST(unit->addBehaviour("Lua", "profile.lua"));
    MUST(game.tick(0.1f));
    const std::string expected("player-a\0b", 10);
    CHECK(profile->name == expected && profile->points == 1);
    const auto checkpoint = MUST(game.serializeGame());

    MUST(writeDocumentFile(path, R"(
        local p = self:getComponent("Profile")
        p.points = 100
        function Update()
            p:rename("broken")
            error("reject this version")
        end
    )"));
    MUST(game.invalidateResource("profile.lua"));
    CHECK_ERROR(game.tick(0.1f));
    CHECK(profile == unit->getComponent<Profile>());
    CHECK(profile->points == 2 && profile->name == expected);
    MUST(game.unloadModule("GameApi"));
    MUST(game.tick(0.1f));
    CHECK(profile->points == 12);
    MUST(game.loadModule(modules[4]));
    MUST(game.tick(0.1f));
    CHECK(profile->points == 14);

    const auto id = unit->id();
    MUST(writeDocumentFile(path, source));
    MUST(game.invalidateResource("profile.lua"));
    MUST(game.loadModule(modules[3]));
    MUST(game.deserializeGame(checkpoint));
    MUST(game.tick(0.1f));
    CHECK(game.findObject(id)->getComponent<Profile>()->points == 2);
}

int main(int argc, char** argv) {
    CHECK(argc == 5);
    const std::filesystem::path root = "lua-bindings-data";
    MUST(writeDocumentFile(root / "unit.lua", R"(
        local health, score, actor
        local frame = 0

        function Start()
            health = assert(self:getComponent("Health"))
            assert(self.getComponent("Health").maximum == health.maximum)
            assert(self:getComponent("Missing") == nil)
            assert(health.current == 0 and health:isAlive() == false)
            health.current = health.maximum
            score = cpp.game.score
            actor = cpp.game.Actor(self.id)
            assert(not pcall(function() return actor:secret() end))
        end

        function Update()
            frame = frame + 1
            local game = cpp.game
            assert(game.Mode.Active == 7)
            assert(game.Actor.active(game.Mode.Active) == true)
            assert(game.Actor.active(game.Mode.Idle) == false)
            assert(score("7") == 1)
            assert(actor:value() == self.id)
            if frame == 4 then
                assert(game.Actor.new(self.id):value() == 2 * self.id)
                actor = nil
                collectgarbage("collect")
            end

            local current = self:getComponent("Health")
            if current == nil then
                local ok, value = pcall(function() return health.current end)
                assert(not ok or value == nil)
                assert(not pcall(function() health.current = 1 end))
                assert(not pcall(function() health:damage(25) end))
                self.setPosition(frame, score(7), -1)
                return
            end

            health:damage(25)
            assert(health:isAlive() == true and health.current == current.current)
            self.setPosition(frame, score(7), health.current)
        end
    )"));

    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    MUST(runtime.loadModule(argv[3]));
    std::vector<GameObject*> units;
    for (int i = 0; i < 32; ++i) {
        auto* unit = MUST(runtime.createObject("unit" + std::to_string(i)));
        MUST(unit->addComponent(Health{0, 100.f + static_cast<float>(unit->id())}));
        MUST(unit->addBehaviour("Lua", "unit.lua"));
        units.push_back(unit);
    }

    auto tick = [&](int frame, int score) {
        MUST(runtime.tick(0.25f));
        for (auto* unit : units) {
            const auto& position = unit->transform().position;
            CHECK(position.x == frame && position.y == score);
            auto* health = unit->getComponent<Health>();
            if (unit == units.front() && frame >= 3) {
                CHECK(!health && position.z == -1);
            } else {
                CHECK(health && health->current == health->maximum - frame * 25);
                CHECK(position.z == health->current);
            }
        }
    };
    tick(1, 7);
    tick(2, 7);
    MUST(units.front()->removeComponent<Health>());
    tick(3, 7);

    MUST(runtime.loadModule(argv[4]));
    tick(4, 14);
    checkRecovery(root, argv);
    checkComponentLookup(root, argv);
    checkScriptInstance(root, argv);
}
