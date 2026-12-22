#include "../Check.hpp"
#include "runtime_checks.hpp"
#include <filesystem>
#include "../../src/examples/AlphaDemo/scripts/cpp/OrbitMotion.hpp"
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/GameLoop.hpp>
#include <Alpha/Engine/Panel.hpp>

using namespace Alpha::Engine;

namespace {
namespace atlas = GameMaterials::gliderMaterial;
static_assert(Script<OrbitMotion>);
constexpr char slot[] = "APITEST";

struct Progress {
    unsigned score{}, player{};
    GameObject::Handle probe{};
};

void checkGameLoop(char* executable) {
    char headless[] = "--headless", limit[] = "--frames", three[] = "3";
    char workers[] = "--workers", two[] = "2", zero[] = "0", custom[] = "--level";
    char* args[]{executable, headless, limit, three, workers, two, custom, zero};
    bool started = false;
    CHECK(Game::run(6, args, [&](Runtime& game) -> Status {
        started = true;
        auto object = game.createObject("hero");
        if (!object) return fail(object.error());
        return {};
    }) == 0);
    CHECK(started);
    unsigned updates = 0;
    CHECK(Game::run(6, args, [](Runtime&) {}, [&](Runtime& game, float dt) {
        CHECK(dt == 1.f / 60);
        if (++updates == 2) game.requestQuit();
    }) == 0);
    CHECK(updates == 2);
    CHECK_ERROR(Game::parseLaunch(3, args, "test"));
    CHECK_ERROR(Game::parseLaunch(8, args, "test"));
    unsigned level = 1;
    auto read = [&](std::string_view flag, int& index, int argc, char** argv) -> Status {
        if (flag != "--level" || ++index >= argc) return fail("Missing level");
        level = unsigned(argv[index][0] - '0');
        return {};
    };
    auto play = [&](Runtime& game, const Game::Launch& launch) -> Status {
        CHECK(level == 0 && launch.config.workers == 2 && launch.config.headless);
        unsigned steps = 0;
        auto stats = MUST(Game::loop(game, launch, [&](float dt) {
            CHECK(dt == 1.f / 60);
            ++steps;
            return game.tick(dt, false);
        }));
        CHECK(steps == 3 && stats.frames == 3);
        CHECK_ERROR(Game::loop(game, launch, [](float) -> Status { return fail("cancel"); }));
        game.requestQuit();
        CHECK(MUST(Game::loop(game, launch)).frames == 0);
        return {};
    };
    CHECK(Game::launch(8, args, "test", play, read) == 0);
}

void checkPackedArchive(Runtime& game) {
    auto empty = MUST(game.serializeGame());
    auto first = MUST(game.createObject("1234567"))->id();
    auto removed = MUST(game.createObject("unused"))->id();
    auto* second = MUST(game.createObject("12345678"));
    auto id = second->id();
    auto handle = MUST(second->addBehaviour("OrbitMotion", "long script argument"));
    MUST(second->addComponent(Rectangle{}));
    MUST(game.destroyObject(removed));
    auto bytes = MUST(game.serializeGame());
    auto other = MUST(game.createObject("a longer object name"))->id();
    CHECK(game.findObject(other)->name() == "a longer object name");
    MUST(game.deserializeGame(bytes));
    CHECK(!game.findObject(removed) && !game.findObject(other));
    CHECK(game.findObject(first) && game.findObject(first)->name() == "1234567");
    second = game.findObject(id);
    CHECK(second && second->name() == "12345678");
    CHECK(second->getComponent<Rectangle>() && second->getComponent<OrbitMotion>());
    CHECK(MUST(game.serializeGame()) == bytes);
    MUST(second->setEnabled(handle, false));
    MUST(game.deserializeGame(empty));
}

void bindAtlas(Runtime& runtime) {
    const auto* material = MUST(runtime.resources().load<atlas::Type>(atlas::path));
    CHECK(MUST(runtime.resources().load<atlas::Type>(std::string(atlas::path))) == material);
    CHECK(MUST(runtime.resources().load<atlas::Type>(std::filesystem::path(atlas::path))) == material);
    CHECK_ERROR(runtime.resources().load<atlas::Type>("unknown.amaterial"));
    CHECK(MUST(runtime.useAtlas<atlas::Type>(atlas::path)) == material);
}

void checkPlayer(GameObject& player, float angle, unsigned ticks) {
    CHECK(player.name() == "Player");
    CHECK(player.getComponent<Sprite>() && player.getComponent<OrbitMotion>());
    const auto* orbit = player.getComponent<Orbit>();
    CHECK(orbit && orbit->angle == angle && orbit->radius == 20.f && orbit->speed == 1.f);
    const auto& position = player.transform().position;
    const float radius = motion::oscillate(20.f, 14.f, angle * 5 + 0.4f);
    CHECK(std::abs(position.x - (240.f + radius * std::cos(angle))) < .001f);
    CHECK(std::abs(position.y - (160.f + radius * std::sin(angle))) < .001f);
    CHECK(position.z == (Game::hasLua ? float(ticks) : 0.f));
}
}

int main(int, char** argv) {
    checkGameLoop(argv[0]);
    auto config = MUST(Game::configuration(argv[0]));
    config.headless = true;
    config.width = 480;
    config.height = 320;
    config.workers = 2;
    config.silent = true;
    if constexpr (Game::hasLua) {
        static unsigned errors;
        auto settings = config;
        settings.onCleanupError = [](const Status& status) noexcept {
            CHECK(!status && status.error().find("cleanup test") != std::string::npos);
            ++errors;
        };
        auto game = MUST(Game::create(argv[0], settings));
        auto saved = MUST(game.createObject("saved"));
        auto id = saved->id();
        MUST(saved->addBehaviour("Lua", "probe.lua"));
        auto bytes = MUST(game.serializeGame());
        for (const char* path : {"failOnDisable.lua", "failOnDestroy.lua"}) {
            auto old = MUST(game.createObject("old"));
            auto previous = old->id();
            MUST(old->addBehaviour("Lua", "probe.lua"));
            MUST(old->addBehaviour("Lua", path));
            MUST(game.tick(.1f));
            auto before = errors;
            CHECK_ERROR(game.deserializeGame(bytes.substr(0, bytes.size() - 1)));
            MUST(game.tick(.1f));
            CHECK(old->transform().position.z == 2 && errors == before);
            MUST(game.deserializeGame(bytes));
            CHECK(errors == before + 1 && !game.findObject(previous));
            MUST(game.tick(.1f));
            CHECK(game.findObject(id)->transform().position.z == 1);
            auto victim = MUST(game.createObject("victim"));
            auto victimId = victim->id();
            MUST(victim->addBehaviour("Lua", path));
            MUST(game.tick(.1f));
            MUST(game.destroyObject(victimId));
            CHECK(!game.findObject(victimId) && errors == before + 2);
        }
    }
    {
        auto runtime = MUST(Game::create(argv[0], config));
        const auto caps = MUST(runtime.capabilities());
        CHECK(caps.graphics.backend == GraphicsBackend::None && caps.lua == Game::hasLua);
        checkRuntime(runtime);
        checkPackedArchive(runtime);
        bindAtlas(runtime);
        GameObject* player = MUST(runtime.createObject("Player"));
        Progress progress{42, player->id()};
        MUST(player->addComponent(Orbit{0, 20, 1}));
        MUST(player->addBehaviour("OrbitMotion"));
        MUST(player->addComponent(Sprite{0, 0, 16, 16}));
        CHECK_ERROR(player->addBehaviour("Lua", "absent.lua"));
        if constexpr (Game::hasLua) progress.probe = MUST(player->addBehaviour("Lua", "probe.lua"));
        CHECK_ERROR(runtime.tick(.25f, RenderFrame{.objectCount = 1}));
        CHECK(player->getComponent<Orbit>()->angle == 0.f);
        MUST(runtime.tick(.25f));
        checkPlayer(*player, .25f, 1);
        CHECK(runtime.draw().draw(Transform{}, Sprite{0, 0, 16, 16}));
        CHECK(runtime.overlay().draw(Transform{}, Sprite{0, 0, 16, 16}));
        MUST(runtime.tick(.25f, false));
        checkPlayer(*player, .25f, 1);
        MUST(runtime.saveGame(slot, progress));
        MUST(runtime.tick(.25f));
        checkPlayer(*player, .5f, 2);
        MUST(runtime.destroyObject(progress.player));
        CHECK(!runtime.findObject(progress.player));
        MUST(runtime.resources().unload(atlas::path));
        CHECK_ERROR(runtime.tick(.25f));
        bindAtlas(runtime);
        MUST(runtime.tick(.25f));
        checkShutdown(runtime);
    }
    {
        auto runtime = MUST(Game::create(argv[0], config));
        bindAtlas(runtime);
        unsigned wrong{};
        CHECK_ERROR(runtime.loadGame(slot, wrong));
        Progress restored{};
        MUST(runtime.loadGame(slot, restored));
        CHECK(restored.score == 42);
        auto* player = runtime.findObject(restored.player);
        CHECK(player);
        checkPlayer(*player, .25f, 1);
        MUST(runtime.tick(.25f));
        checkPlayer(*player, .5f, 2);
        if constexpr (Game::hasLua) {
            MUST(player->setEnabled(restored.probe, false));
            MUST(runtime.tick(.25f));
            checkPlayer(*player, .75f, 2);
            MUST(player->removeBehaviour(restored.probe));
        }
        MUST(runtime.destroyObject(restored.player));
        CHECK_ERROR(runtime.destroyObject(restored.player));
        auto panel = MUST(UI::Panel().label("Пауза", "title").button("Resume", "resume")
                                     .slider("level", .25f).build(runtime));
        MUST(runtime.tick(.1f));
        auto* button = panel.get<UI::Button>("resume");
        CHECK(button && button->focused);
        MUST(panel.setText("title", "Играть"));
        CHECK(panel.get<UI::Text>("title")->text == "Играть");
        MUST(panel.show(false));
        MUST(runtime.tick(.1f));
        CHECK(!button->focused);
        MUST(panel.destroy());
        CHECK(!panel.object("title"));
        runtime.requestQuit();
        CHECK(runtime.shouldQuit());
    }
    CHECK(std::remove("BAALPHA-APITEST.aslot") == 0);
}
