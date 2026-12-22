#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/Material.hpp>

#include <fstream>
#include <vector>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

#if ALPHA_DOCUMENT_FORMATS
static void settingsDrafts(const fs::path& root, char** argv) {
    const auto file = root / "drafts.json";
    Config config{.workers = 2, .assetRoot = root, .headless = true,
                  .settingsFile = file, .watchSettings = false};
    config.game["controls"] = Alpha::Json::Object{{"sensitivity", 0.5}, {"layout", "left"}};
    MUST(writeDocumentFile(root / "drafts.lua", R"(
        local first, second = Engine.settings(), engine.settings()
        function Start()
            assert(first.controls == first.game.controls and first.controls.sensitivity == 0.5)
            assert(first.audio == nil and first.performance.workers == 2)
            first.graphics.vsync = false
            first.graphics.maxFps = 157
            assert(first.graphics.msaaSamples == 1)
            first.graphics.msaaSamples = 3
            assert(not first.apply())
            first.graphics.msaaSamples = 4
            first.controls.sensitivity = 0.8
            assert(second.graphics.vsync and second.graphics.maxFps == 0 and first:maxFps() == 0)
            assert(second.controls.sensitivity == 0.5)
            first.performance.workers = -2
            local ok, reason = first.apply()
            assert(ok == nil and type(reason) == "string" and first.maxFps() == 0)
            first.performance.workers = 3
            assert(first.performance.adaptive)
            first.performance.adaptive = false
            assert(first.hotReload.enabled and first.hotReload.modules and first.hotReload.resources)
            first.hotReload.groups.graphics = false
            first.hotReload.assets.shaders = true
            first.hotReload.files["shaders/locked.ashader"] = false
            assert(second.hotReload.groups.graphics == nil)
            first.game.bad = first.game
            assert(not first:apply())
            first.game.bad = function() end
            assert(not first.apply())
            first.game.bad = { [false] = 1 }
            assert(not first.apply())
            first.game.bad = { [1] = 1, [3] = 2 }
            assert(not first.apply())
            first.game.bad = math.huge
            assert(not first.apply())
            first.game.bad = nil
            first.custom = {keys = {"up", "down"}, enabled = false}
            assert(first:apply())
            second.controls.layout = "right"
            second.hotReload.systems.GameScripts = false
            second.hotReload.groups.audio = false
            assert(second.apply())
            assert(first.apply())
            assert(first:save())
        end
    )"));
    auto runtime = MUST(Runtime::create(config));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    auto* player = MUST(runtime.createObject("settings"));
    MUST(player->addBehaviour("Lua", "drafts.lua"));
    MUST(runtime.tick(0.01f));
    CHECK(runtime.settings().restartRequired());
    const auto saved = MUST(loadSettings(file));
    CHECK(!saved.graphics.vsync && saved.graphics.maxFps == 157 && saved.performance.workers == 3);
    CHECK(saved.graphics.msaaSamples == 4);
    CHECK(!saved.performance.adaptive && !runtime.jobs().adaptive());
    CHECK(!saved.game.contains("hotReload"));
    CHECK(!saved.hotReload.moduleEnabled("GameScripts") && saved.hotReload.moduleEnabled("AlphaLua"));
    CHECK(!saved.hotReload.moduleEnabled("AlphaRenderer") && !saved.hotReload.moduleEnabled("AlphaAudio"));
    CHECK(saved.hotReload.resourceEnabled("shaders/live.ashader"));
    CHECK(!saved.hotReload.resourceEnabled("shaders/locked.ashader"));
    struct Controls { std::string layout; double sensitivity; };
    const auto controls = MUST(saved.get<Controls>("controls"));
    CHECK(controls.layout == "right" && controls.sensitivity == 0.8);
    struct Custom { std::vector<std::string> keys; bool enabled; };
    const auto custom = MUST(saved.get<Custom>("custom"));
    CHECK(!custom.enabled && custom.keys == std::vector<std::string>{"up", "down"});
    CHECK(!saved.game.contains("bad"));

    MUST(writeDocumentFile(root / "worker-options.lua", R"(
        function Update()
            local s = engine.settings()
            s.game.workers = {[self.name] = true}
            assert(s.apply())
            assert(s.save())
        end
    )"));
    for (int i = 0; i < 16; ++i) {
        auto* worker = MUST(runtime.createObject("worker" + std::to_string(i)));
        MUST(worker->addBehaviour("Lua", "worker-options.lua"));
    }
    MUST(writeDocumentFile(root / "reject.lua", R"(
        function Update()
            local s = engine.settings()
            s.graphics.maxFps = 999
            assert(s.apply())
            assert(s.save())
            error("discard settings batch")
        end
    )"));
    const auto reject = MUST(player->addBehaviour("Lua", "reject.lua"));
    const auto rejected = runtime.tick(0.01f);
    CHECK(!rejected && rejected.error().find("discard settings batch") != std::string::npos);
    CHECK(!MUST(runtime.currentSettings()).game.contains("workers"));
    CHECK(!MUST(loadSettings(file)).game.contains("workers"));
    CHECK(runtime.settings().maxFps() == 157 && MUST(loadSettings(file)).graphics.maxFps == 157);
    MUST(player->removeBehaviour(reject));
    MUST(runtime.tick(0.01f));
    const auto next = MUST(loadSettings(file));
    CHECK(MUST(next.get<Alpha::Json::Object>("workers")).size() == 16);
}
#endif

static void preferences(const fs::path& root, char** argv) {
    const auto file = root / "options.asav";
    Config config{.workers = 2, .assetRoot = root, .headless = true,
                  .settingsFile = file, .watchSettings = false};
    MUST(writeDocumentFile(root / "preferences.lua", R"(
        local options = engine.settings()
        local frame = 0
        function Update()
            frame = frame + 1
            if frame == 1 then
                assert(not options.restartRequired() and options.maxFps() == 0)
                assert(not options.setMaxFps(-1))
                assert(options.setMaxFps(157))
                if options.setString then
                    assert(options.setString("language", "ru"))
                    assert(options.setBool("tutorial", false))
                    assert(options.setNumber("volume", 0.5))
                    assert(not options.getNumber("language"))
                    assert(not options.setNumber("volume", math.huge))
                    assert(not options.getString("missing"))
                end
                assert(options.save())
            elseif frame == 2 then
                assert(options.setMaxFps(0))
                if options.setString then assert(options.setString("language", "en")) end
                assert(options.reload())
            else
                assert(options.maxFps() == 157)
                if options.getString then
                    assert(options.getString("language") == "ru")
                    assert(options.getBool("tutorial") == false)
                    assert(options.getNumber("volume") == 0.5)
                end
            end
        end
    )"));
    auto runtime = MUST(Runtime::create(config));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    auto* player = MUST(runtime.createObject("settings"));
    MUST(player->addBehaviour("Lua", "preferences.lua"));
    MUST(runtime.tick(0.01f));
    const auto saved = MUST(loadSettings(file));
    CHECK(saved.graphics.maxFps == 157);
#if ALPHA_DOCUMENT_FORMATS
    CHECK(MUST(saved.get<std::string>("language")) == "ru");
    CHECK(!MUST(saved.get<bool>("tutorial")));
    CHECK(MUST(saved.get<double>("volume")) == 0.5);
#endif
    MUST(runtime.tick(0.01f));
    MUST(runtime.tick(0.01f));
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    std::error_code error;
    const auto root = fs::current_path(error) / "lua-data";
    CHECK(!error);
    fs::create_directories(root, error);
    CHECK(!error);
    preferences(root, argv);
#if ALPHA_DOCUMENT_FORMATS
    settingsDrafts(root, argv);
#endif
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    auto edit = [&](const char* source) {
        std::ofstream file(root / "test.lua");
        file << source;
        file.close();
        CHECK(file.good());
        test::edited(runtime, "test.lua");
    };
    edit(R"(
        local ticks, starts = 0, 0
        local resources = ctx.resources()
        assert(rawequal(resources, Resources) and resources.owner == nil and ctx.owner == nil)
        resources.owner, ctx.owner = self.id, self.id
        local missing, reason = resources.load("missing.unknown")
        assert(missing == nil and type(reason) == "string")
        assert(ctx.getComponent("Missing") == nil)
        function Awake()
            assert(jit.version and self.name:sub(1, 4) == "unit")
            if jit.arch == "x64" and (jit.os == "Windows" or jit.os == "Linux") then
                assert(jit.status(), "Expected the desktop LuaJIT compiler to be enabled")
            end
            assert(rawequal(ctx.getComponent("Transform"), self.getComponent("Transform")))
            local windows = engine.windows()
            assert(windows.count() == 0 and not windows.main())
            assert(not windows.focused() and not windows.get(1))
            local extra, reason = engine.windows().create("Preview", 200, 120)
            assert(extra == nil and type(reason) == "string")
            self.setPosition(self.id, 0, 0)
        end
        function OnEnable() self.setRotation(1, 0, 0) end
        function Start() starts = starts + 1 end
        function Update(dt)
            ticks = ticks + 1
            assert(ctx.resources().owner == self.id and ctx.owner == self.id)
            local x, y = self.position()
            self.setPosition(x, y + dt * ticks, starts)
        end
        function OnDisable() self.setRotation(-1, 0, 0) end
        function OnDestroy() self.setScale(0, 0, 0) end
    )");

    std::vector<std::pair<GameObject*, GameObject::Handle>> units;
    for (int i = 0; i < 64; ++i) {
        auto* unit = MUST(runtime.createObject("unit" + std::to_string(i)));
        units.emplace_back(unit, MUST(unit->addBehaviour("Lua", "test.lua")));
    }
    MUST(runtime.tick(0.5f));
    for (auto [unit, handle] : units) {
        const auto& p = unit->transform().position;
        CHECK(p.x == static_cast<float>(unit->id()) && p.y == 0.5f && p.z == 1);
        if (unit != units.front().first)
            MUST(unit->removeBehaviour(handle));
    }

    auto [unit, handle] = units.front();
    const auto& t = unit->transform();
    MUST(unit->setEnabled(handle, false));
    MUST(runtime.tick(0.5f));
    CHECK(t.rotation.x == -1 && t.position.y == 0.5f);
    CHECK(units.back().first->transform().scale.x == 0);
    MUST(unit->setEnabled(handle, true));
    MUST(runtime.tick(0.5f));
    CHECK(t.rotation.x == 1 && t.position.y == 1.5f && t.position.z == 1);

    edit("function Update(");
    CHECK_ERROR(runtime.tick(0.5f));
    CHECK(t.position.y == 3);
    edit("function Update() self.setPosition(0, 100, 0) error('bad edit') end");
    const auto badEdit = runtime.tick(0.5f);
    CHECK(!badEdit && badEdit.error().find("bad edit") != std::string::npos);
    CHECK(t.position.y == 5);
    MUST(runtime.tick(0.5f));
    CHECK(t.position.y == 7.5f);
    edit("function Start() self.setPosition(0, 9, 0) end\n"
         "function Update(dt) local _, y = self.position() self.setPosition(0, y - dt, 0) end");
    MUST(runtime.tick(0.5f));
    CHECK(t.position.y == 8.5f);

    edit(R"(
        assert(self.GetComponent == nil)
        assert(ctx.GetComponent == nil and ctx.resources().owner == nil)
        local transform = ctx.getComponent("Transform")
        local p = self:getComponent("Transform").position
        local r, s = transform.rotation, transform.scale
        function Awake()
            transform.position = {x = 1, y = 2, z = 3}
            assert(not pcall(function() transform.position = {x = 10, y = 20} end))
            assert(not pcall(function() p.w = 4 end))
            assert(not pcall(function() p.x = math.huge end))
            local x, y, z = transform.position()
            assert(x == 1 and y == 2 and z == 3)
            transform.scale = transform.position
            transform.setPosition(0, 2, 3)
            assert(s.x == 1 and s.y == 2 and s.z == 3)
            transform.setRotation(4, 5, 6)
            transform.setScale(7, 8, 9)
        end
        function Start()
            local x, y, z = self.position()
            assert(x == 0 and y == 2 and z == 3)
            self.setPosition(1, y, z)
        end
        function Update()
            local x, y, z = self.position()
            assert(p.x == x and p.y == y and p.z == z)
            p.x, r.y, s.z = p.x + 1, r.y + 2, s.z + 3
            assert(self.position() == p.x)
            if p.y < 0 then error("live update failed") end
        end
    )");
    MUST(runtime.tick(0.5f));
    CHECK(t.position.x == 2 && t.position.y == 2 && t.position.z == 3);
    CHECK(t.rotation.x == 4 && t.rotation.y == 7 && t.rotation.z == 6);
    CHECK(t.scale.x == 7 && t.scale.y == 8 && t.scale.z == 12);

    unit->transform().position.x = 10;
    edit(R"(
        local t = self.getComponent("Transform")
        t.position.x = 100
        function Update()
            t.rotation.y, t.scale.z = 200, 300
            error("transform reload failed")
        end
    )");
    const auto rejected = runtime.tick(0.5f);
    CHECK(!rejected && rejected.error().find("transform reload failed") != std::string::npos);
    CHECK(t.position.x == 11 && t.rotation.y == 9 && t.scale.z == 15);

    unit->transform().position.y = -1;
    const auto failed = runtime.tick(0.5f);
    CHECK(!failed && failed.error().find("live update failed") != std::string::npos);
    CHECK(t.position.x == 11 && t.position.y == -1 && t.rotation.y == 9 && t.scale.z == 15);

    CHECK(unit->getComponent<Material>() == nullptr);
    auto* peer = units.back().first;
    MUST(peer->addBehaviour("Lua", "test.lua"));
    edit(R"(
        function Update()
            local x, y, z = self.position()
            self.setPosition(x + 1, y, z)
            if self.name == "unit0" and x == 12 then
                self.getComponent("Missing").setValue(1)
            end
        end
    )");
    MUST(runtime.tick(0.1f));
    const auto otherX = peer->transform().position.x;
    const auto missing = runtime.tick(0.1f);
    CHECK(!missing && missing.error().find("nil") != std::string::npos);
    CHECK(missing.error().find("test.lua") != std::string::npos && missing.error().find("unit0") != std::string::npos);
    CHECK(t.position.x == 12 && peer->transform().position.x == otherX + 1);
    MUST(runtime.tick(0.1f));
    CHECK(t.position.x == 12 && peer->transform().position.x == otherX + 2);
    edit("function Update() if not ctx.getComponent('Missing') then self.setPosition(42, 0, 0) end end");
    MUST(runtime.tick(0.1f));
    CHECK(t.position.x == 42 && peer->transform().position.x == 42);
}
