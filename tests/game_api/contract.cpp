#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/Game.hpp>
#include "scripts/cpp/Player.hpp"

using namespace Alpha::Engine;

static_assert(Script<Player>);

struct Starlight {
    static constexpr auto shader = "shaders/starlight.slang";
    static constexpr auto source = "materials/glider.mat";
    float brightness = 1.f;
    AssetRef<Texture> image{"materials/glider.material.json"};
};

int Alpha::Engine::runGame(Runtime& game) {
    constexpr char path[] = "saves/player.asav";
    constexpr char step[] = "player/step.asav";
    auto unknown = game.hasModule("MissingModule");
    if (!unknown || *unknown || game.loadModule("MissingModule")) return 28;
    if (!game.settings().setMaxFps(30) || !game.saveSettings() ||
        !game.settings().setMaxFps(60) || !game.reloadSettings() || game.settings().maxFps() != 30) return 1;
#if __has_include(<string>)
    auto raw = game.loadResource(Starlight::source).get();
    if (!raw || raw->bytes.empty() || !raw->version || !game.invalidateResource(Starlight::source)) return 24;
    auto fresh = game.loadResource(Starlight::source).get();
    if (!fresh || fresh->bytes != raw->bytes || fresh->version == raw->version) return 25;
    if (game.loadResource("../invalid").get()) return 26;
    auto options = game.currentSettings();
    if (!options || options->graphics.maxFps != 30) return 20;
    options->graphics.maxFps = 60;
    if (!game.applySettings(*options) || game.settings().maxFps() != 60) return 21;
    options->graphics.width = 0;
    if (game.applySettings(*options) || game.settings().maxFps() != 60) return 22;
    if (!game.reloadSettings() || game.settings().maxFps() != 30) return 23;
#endif
    if (!game.resources().saveAsync(step, 2u).get()) return 2;
    auto loaded = game.resources().loadAsync<unsigned>(step).get();
    if (!loaded || *loaded != 2) return 3;
    if (!game.registerComponents<Speed, Starlight>()) return 16;
    auto object = game.createObject("Hero");
    if (!object || !(*object)->addComponent(Speed{4})) return 4;
    auto material = game.resources().load<Material>(Starlight::source);
    if (!material || !(*material)->valid() || !((*material)->texture == "materials/glider.amaterial") ||
        !(*material).version() || !(*object)->addComponent(Starlight{.75f}) ||
        !(*object)->addComponent(Sprite{16, 0, 16, 16})) return 13;
    auto handle = (*object)->addBehaviour("Player", "player");
    if (!handle || !game.tick(.25f)) return 5;
    auto name = game.shared().get("last");
    if (!name || *name != "Hero" || (*object)->transform().position.x != 2.f) return 6;
    const auto id = (*object)->id();
    const auto invalid = (1ull << 32) + id;
    if (game.findObject(invalid) || game.destroyObject(invalid) || !game.findObject(id)) return 27;
    unsigned score = 7;
    auto saved = game.saveGameAsync(path, score);
    score = 8;
    if (!game.destroyObject(id) || !saved.get()) return 7;
    if (!game.loadGame(path, score) || score != 7) return 8;
    auto* restored = game.findObject(id);
    if (!restored || !restored->setEnabled(*handle, false) || !game.tick(.25f)) return 9;
    auto* light = restored->getComponent<Starlight>();
    if (!light || light->brightness != .75f) return 14;
    auto image = light->image.load(game.resources());
    if (!image || (*image)->width != 32 || (*image)->height != 16 || (*image)->pixels.size() != 32 * 16 * 4) return 15;
    auto* player = restored->getComponent<Player>();
    if (!player || player->state != 1 || !restored->setEnabled(*handle, true)) return 10;
    int calls = 0;
    if (!game.tick(.25f, false, [&] { ++calls; }) || calls != 1 || player->state != 1) return 29;
    if (!game.tick(.25f, RenderFrame{}) || player->state != 2 || restored->transform().position.x != 4.f) return 11;
    if (!restored->removeBehaviour(*handle) || restored->getComponent<Player>()) return 12;
#if __has_include(<string>) && __has_include(<string_view>)
    auto bytes = game.serializeGame();
    if (!bytes || !game.destroyObject(id) || !game.deserializeGame(*bytes)) return 17;
    bytes->back() ^= 1;
    if (game.deserializeGame(*bytes) || game.serializeGame("unsupported")) return 18;
    if (!game.findObject(id) || game.findObject(id)->transform().position.x != 4.f) return 19;
#endif
    return 0;
}
