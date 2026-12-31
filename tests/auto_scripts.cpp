#include "Check.hpp"
#include "auto_scripts/settings/Options.hpp"
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;

#if ALPHA_DOCUMENT_FORMATS
static void moduleSettings(char** argv) {
    using namespace game;
    Config config{.workers = 2, .headless = true, .settingsFile = "module-settings.json", .watchSettings = false};
    config.game["movement"] = Alpha::Json::Object{{"axis", Alpha::Json::Object{{"invert", true}}}};
    auto runtime = MUST(Runtime::create(config));
    const auto options = runtime.settings();
    CHECK_ERROR(options.get<Movement>());
    MUST(runtime.loadModule(argv[1]));
    CHECK(MUST(options.get<Movement>()).axis.step == 2);
    auto conflict = runtime.loadModule(argv[3]);
    CHECK(!conflict && conflict.error().contains("Duplicate settings section"));
    CHECK(!MUST(runtime.hasModule("OtherOptions")));
    auto* probe = MUST(runtime.createObject("observer"));
    MUST(probe->addBehaviour("SettingsProbe"));
    auto check = [&](float offset, float notifications, float zoom) {
        MUST(runtime.tick(0));
        const auto p = probe->transform().position;
        CHECK(p.x == offset && p.y == notifications && p.z == zoom);
    };
    check(-2, 1, 1);
    MUST(runtime.jobs().submit([options] { return options.set(Movement{{5, false}}); }).get());
    MUST(options.set(View{3}));
    CHECK_ERROR(options.set(Movement{{-1, false}}));
    CHECK_ERROR(options.reload());
    MUST(options.save());
    CHECK(MUST(options.get<Movement>()).axis.step == 2);
    check(-2, 1, 1);
    check(5, 2, 3);
    MUST(runtime.reloadSettings());
    check(5, 2, 3);
    MUST(writeDocumentFile(config.settingsFile, R"({"game":{"movement":{"axis":{"step":7}},"view":{"zoom":false}}})"));
    CHECK_ERROR(runtime.reloadSettings());
    check(5, 2, 3);
    MUST(writeDocumentFile(config.settingsFile, R"({"game":{"movement":{"axis":{"step":7}}}})"));
    MUST(runtime.reloadSettings());
    check(7, 3, 1);
    MUST(runtime.loadModule(argv[2]));
    check(7, 1, 1);
    MUST(runtime.unloadModule("AutoScripts"));
    MUST(options.set(Movement{{-1, false}}));
    MUST(runtime.tick(0));
    CHECK_ERROR(runtime.loadModule(argv[1]));
    MUST(options.set(Movement{{8, true}}));
    MUST(runtime.tick(0));
    MUST(runtime.loadModule(argv[1]));
    check(-8, 1, 1);
}
#endif

int main(int argc, char** argv) {
#if ALPHA_DOCUMENT_FORMATS
    CHECK(argc == 4);
    moduleSettings(argv);
#else
    CHECK(argc == 3);
#endif
    auto runtime = MUST(Runtime::create({.workers = 2, .headless = true}));
    {
        auto probe = MUST(Runtime::create({.workers = 2, .headless = true}));
        MUST(probe.loadModule(argv[1]));
        GameInput pad{unsigned(GameButton::Right), unsigned(GameButton::Cross)};
        // Warm the no-script schedule, then add and remove scripts between ticks.
        MUST(probe.advanceScripts(1.f / 60, pad));
        auto* actor = MUST(probe.createObject("input"));
        MUST(probe.advanceScripts(1.f / 60, pad));
        auto handle = MUST(actor->addBehaviour("StepCounter"));
        MUST(probe.advanceScripts(1.f / 60, pad));
        pad.pressed = 0;
        MUST(probe.advanceScripts(1.f / 60, pad));
        CHECK(actor->transform().position.x == 12);
        MUST(actor->removeBehaviour(handle));
        auto* another = MUST(probe.createObject("other"));
        MUST(probe.tick(1.f / 60));
        MUST(another->addBehaviour("StepCounter"));
        MUST(probe.advanceScripts(1.f / 60, pad));
        CHECK(actor->transform().position.x == 12 && another->transform().position.x == 1);
        MUST(probe.tick(1.f / 60));
        CHECK(another->transform().position.y == 2);
    }
    auto* player = MUST(runtime.createObject("Player"));
    const auto id = player->id();
    CHECK_ERROR(player->addBehaviour("Mover"));

    auto checkTypes = [&] {
        CHECK(MUST(runtime.hasModule("AutoScripts")));
        for (const char* name : {"StepState", "Utility", "MissingScript"}) {
            auto result = player->addBehaviour(name);
            CHECK(!result && result.error() == std::string("Unknown behaviour: ") + name);
        }
    };
    auto checkPosition = [&](float x, float steps) {
        const auto& position = player->transform().position;
        CHECK(position.x == x && position.y == steps);
        CHECK(position.z == 1);
    };

    MUST(runtime.loadModule(argv[1]));
    checkTypes();
    auto* timer = MUST(runtime.createObject("clock"));
    const auto timerId = timer->id();
    MUST(timer->addBehaviour("Timer"));
    CHECK_ERROR(player->addBehaviour("Sprinter"));
    MUST(player->addBehaviour("Mover", "right"));
    MUST(player->addBehaviour("StepCounter"));
    MUST(runtime.tick(0.5f));
    MUST(runtime.tick(0.5f));
    checkPosition(1, 2);
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(timer->transform().position.y == 2);
#endif
    const auto checkpoint = MUST(runtime.serializeGame());

    MUST(runtime.tick(1));
    checkPosition(2, 3);
    MUST(runtime.deserializeGame(checkpoint));
    player = runtime.findObject(id);
    CHECK(player);
    checkPosition(1, 2);
    MUST(runtime.tick(0.5f));
    checkPosition(1.5f, 3);
    CHECK(runtime.findObject(timerId)->transform().position.x == 3);
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(runtime.findObject(timerId)->transform().position.y == 1);
#endif

    MUST(runtime.loadModule(argv[2]));
    checkTypes();
    auto* runner = MUST(runtime.createObject("Runner"));
    MUST(runner->addBehaviour("Sprinter", "right"));
    MUST(runtime.tick(0.5f));
    checkPosition(3, 13);
    CHECK(runtime.findObject(timerId)->transform().position.x == 4);
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(runtime.findObject(timerId)->transform().position.y == 1);
#endif
    CHECK(runner->transform().position.x == 3);

    auto rollback = runtime.loadModule(argv[1]);
    CHECK(!rollback && rollback.error() == "Replacement omits attached behaviour: Sprinter");
    MUST(runtime.tick(0.5f));
    checkPosition(4.5f, 23);
    CHECK(runner->transform().position.x == 6);

    MUST(runtime.deserializeGame(checkpoint));
    player = runtime.findObject(id);
    CHECK(player);
    MUST(runtime.tick(0.5f));
    checkPosition(2.5f, 12);
    MUST(runtime.unloadModule("AutoScripts"));
    CHECK_ERROR(player->addBehaviour("StepCounter"));
}
