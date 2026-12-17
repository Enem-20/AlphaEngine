#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <atomic>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

static std::atomic_int messages{};

#if ALPHA_DOCUMENT_FORMATS
static void scoreSettings(const fs::path& root, char** argv) {
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    for (int i : {1, 2, 4}) MUST(runtime.loadModule(argv[i]));
    MUST(writeDocumentFile(root / "scoring.lua", R"(
        function Start()
            local settings = engine.settings()
            assert(settings.scoring.rules.multiplier == 1)
            settings.scoring.rules.multiplier = 0
            local ok, why = settings.apply()
            assert(not ok and why:find("multiplier"))
            settings.scoring.rules.multiplier = 3
            assert(settings.apply())
        end
        function Update()
            local options = engine.settings()
            self.setPosition(engine.game.score(5), options.scoring.rules.multiplier, 0)
            if engine.game.bonus then
                options.scoring.enabled = not options.scoring.enabled
                assert(options.apply())
            end
        end
    )"));
    auto* object = MUST(runtime.createObject("player"));
    MUST(object->addBehaviour("Lua", "scoring.lua"));
    auto tick = [&](float score, float multiplier) {
        MUST(runtime.tick(0.1f));
        auto p = object->transform().position;
        CHECK(p.x == score && p.y == multiplier);
    };
    tick(5, 1);
    tick(15, 3);
    MUST(runtime.loadModule(argv[5]));
    tick(30, 3);
    auto rejected = runtime.loadModule(argv[4]);
    CHECK(!rejected && rejected.error().contains("scoring"));
    tick(0, 3);
    tick(30, 3);
}
#endif

static void scenes(const fs::path& root, char** argv) {
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    auto* goal = MUST(runtime.createObject("goal"));
    goal->transform().position.x = 77;
    const auto id = goal->id();
    MUST(runtime.saveGame(root / "Level1.asav"));
#if ALPHA_DOCUMENT_FORMATS
    MUST(runtime.saveGame(root / "Level2.cbor"));
#endif
    MUST(runtime.destroyObject(id));
    MUST(writeDocumentFile(root / "bad.asav", "bad save"));
    MUST(writeDocumentFile(root / "load.lua", R"(
        function Update()
            assert(Engine.Scene.load(self.name))
            assert(not Engine.Scene.load("unused"))
            self.setPosition(5, 0, 0)
        end
    )"));
    auto add = [&](const char* name) {
        auto* player = MUST(runtime.createObject(name));
        MUST(player->addBehaviour("Lua", "load.lua"));
        return player;
    };
    for (auto name : {"bad", "../Level1", "missing"}) {
        auto* player = add(name);
        CHECK_ERROR(runtime.tick(0.1f));
        CHECK(player->transform().position.x == 5);
        MUST(runtime.destroyObject(player->id()));
    }
    add("Level1");
    MUST(runtime.tick(0.1f));
    CHECK(runtime.findObject(id) && runtime.findObject(id)->transform().position.x == 77);
#if ALPHA_DOCUMENT_FORMATS
    MUST(runtime.destroyObject(id));
    add("Level2.cbor");
    MUST(runtime.tick(0.1f));
    CHECK(runtime.findObject(id) && runtime.findObject(id)->name() == "goal");
#endif
}

int main(int argc, char** argv) {
    CHECK(argc == 7 || argc == 8);
    const fs::path root = "lua-engine-data";
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .windowTitle = "Tests",
        .width = 320, .height = 200, .headless = true,
        .onLog = [](std::string_view msg) noexcept { if (msg == "start") ++messages; }}));
    for (int i : {1, 2, 3}) MUST(runtime.loadModule(argv[i]));
    const auto modules = root / "modules";
    std::error_code ec;
    fs::create_directories(modules, ec);
    CHECK(!ec);
    auto path = modules / fs::path(argv[4]).filename();
    CHECK(fs::copy_file(argv[4], path, fs::copy_options::overwrite_existing, ec));
    if constexpr (test::automaticModules) MUST(runtime.watchDirectory(modules));
    else MUST(runtime.loadModule(path));
    if (argc == 8) MUST(runtime.loadModule(argv[7]));
#ifdef ALPHA_TEST_HINTS
    const auto file = root / "Engine.lua";
    MUST(writeDocumentFile(file, "---@meta\n-- AlphaEngine generated module API\nEngine = {}\n"));
    MUST(runtime.enableLuaHints(file));
    auto hints = [&] { return MUST(readDocumentFile(file)); };
    CHECK(hints().contains("function Engine.Log.info(message)"));
#if ALPHA_DOCUMENT_FORMATS
    CHECK(hints().contains("---@class Alpha.Engine.Settings\n---@field graphics { backend: string, vsync: boolean"));
    CHECK(hints().contains("---@field performance { workers: integer, adaptive: boolean }"));
    CHECK(hints().contains("---@field apply fun(): boolean?, string?"));
#endif
    CHECK(!hints().contains("bonus"));
    if (argc == 8) CHECK(hints().contains("function Engine.Input.isKeyPressed(key)"));
#endif
    MUST(writeDocumentFile(root / "check_service.lua", R"(
        local score = Engine.game.score
        local actor = Engine.game.Actor(3)
        local makeActor = engine.game.makeActor
        local retained = assert(makeActor(4))
        local stats = retained.stats
        local doubled = retained.stats().doubled
        local secondStats
        retained = nil
        function Start()
            collectgarbage()
            local missing, reason = makeActor(0)
            assert(missing == nil and reason == "Cannot create actor")
            local spawned = assert(makeActor(5))
            local ok, err = spawned.setId(-1)
            assert(ok == nil and err == "Invalid actor ID" and spawned.id == 5)
            assert(spawned.setId(8) == true)
            assert(spawned.stats().points == 8 and spawned.stats().label == "actor-8")
            Engine.Log.info("start")
            assert(Engine.Application.isHeadless() and Engine.Jobs.workerCount() == 4)
            assert(Engine.Window.title() == "Tests")
            assert(Engine.Window.width() == 320 and Engine.Window.height() == 200)
            assert(not pcall(Engine.Log.info, 1))
            assert(Engine.game.Actor.active(Engine.game.Mode.Active))
            assert(score("abc") == 3)
            if self.name == "renderer" then
                assert(Engine.Renderer.backend() == "headless" and Engine.Renderer.presentedFrames() == 0)
                assert(not Engine.Input.isKeyPressed(Key.Space) and not Engine.Input.isKeyDown(Key.A))
                assert(not pcall(Engine.Input.isKeyDown, -1))
            end
        end
        function Update()
            local worker = Engine.Jobs.workerIndex()
            assert(worker >= 0 and worker < Engine.Jobs.workerCount())
            assert(cpp.game.score(5) == 5 and actor:value() == 3)
            local original = stats()
            assert(original.points == 4 and original.doubled() == 8 and doubled() == 8)
            if Engine.game then
                assert(makeActor(5).stats().points == score(5))
                local bonus = Engine.game.bonus and Engine.game.bonus() or 0
                self.setPosition(score(5), Engine.game.Actor.new(3):value(), bonus)
                if bonus ~= 0 then
                    secondStats = makeActor(7).stats
                    collectgarbage()
                end
            else
                assert(not pcall(score, 5))
                assert(secondStats().doubled() == 28)
                Engine.Application.requestQuit()
            end
        end
    )"));
    std::vector<GameObject*> objects;
    for (int i = 0; i < 16; ++i) {
        auto* object = MUST(runtime.createObject(argc == 8 ? "renderer" : "logic"));
        MUST(object->addBehaviour("Lua", "check_service.lua"));
        objects.push_back(object);
    }
    auto tick = [&](int version) {
        MUST(runtime.tick(0.1f));
        for (auto* object : objects) {
            auto p = object->transform().position;
            CHECK(p.x == version * 5 && p.y == version * 3 && p.z == (version == 2 ? 42 : 0));
        }
    };
    tick(1);
#ifdef ALPHA_TEST_HINTS
    CHECK(hints().contains("function Engine.game.score(") && !hints().contains("context"));
    CHECK(hints().contains("function Engine.game.makeActor(id)"));
#if ALPHA_DOCUMENT_FORMATS
    CHECK(hints().contains("---@field scoring { rules: { multiplier: integer } }"));
#endif
#endif
    CHECK(fs::copy_file(argv[5], path, fs::copy_options::overwrite_existing, ec));
    fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(2), ec);
    CHECK(!ec);
    tick(1);
    if constexpr (!test::automaticModules) MUST(runtime.loadModule(path));

    tick(2);
    CHECK_ERROR(runtime.loadModule(argv[6]));
    tick(2);
#ifdef ALPHA_TEST_HINTS
    CHECK(hints().contains("function Engine.game.bonus()"));
#if ALPHA_DOCUMENT_FORMATS
    CHECK(hints().contains("---@field scoring { rules: { multiplier: integer }, enabled: boolean }"));
    CHECK(!hints().contains("---@field scoring { rules: { multiplier: integer } }"));
#endif
#endif
    MUST(runtime.unloadModule("Service"));
    MUST(runtime.tick(0.1f));
    CHECK(runtime.shouldQuit() && messages == 16);
#ifdef ALPHA_TEST_HINTS
    CHECK(!hints().contains("Engine.game") && hints().contains("Engine.Scene.load"));
    CHECK(!hints().contains("---@field scoring "));
#endif
    scenes(root, argv);
#if ALPHA_DOCUMENT_FORMATS
    scoreSettings(root, argv);
#endif
}
