#include "World.hpp"
#include "Report.hpp"

int Alpha::Engine::runGame(Runtime& runtime) {
    using namespace Glider;
    constexpr float dt = 1.f / 60.f;
    constexpr char saveSlot[] = "ALPHA03";
    Palette palette;
    auto prepared = runtime.jobs().invokeAll([&] { return loadPalette(runtime, palette); }, makeChime);
    if (!prepared) return reportError("Prepare glider palette and sound", prepared);
    const auto ping = runtime.audio().uploadSound(chime, sizeof(chime));
    if (!ping) return reportError("Upload chime", ping);
    if (auto r = runtime.resources().add("ping", *ping); !r) return reportError("Register chime", r);
    auto sound = runtime.resources().load<Sound>("ping");
    if (!sound) return reportError("Load chime", sound);

    auto player = spawn(runtime);
    if (!player) return reportError("Create Glider scene", player);
    const auto playerId = *player;
    auto* score = runtime.ui().createObject();
    auto* pause = runtime.ui().createObject();
    if (!score || !pause || !score->addComponent(UI::RectTransform{.x=10, .y=10, .width=90, .height=4}) ||
        !pause->addComponent(UI::RectTransform{.x=115, .y=35, .width=90, .height=20, .visible=false}) ||
        !pause->addComponent(UI::Label{"PAUSE", 15})) return reportError("Create HUD", "Widget or component capacity exceeded");
    auto* meter = score->addComponent(UI::ProgressBar{0, 0x57497aff, 0xffce72ff});
    if (!meter) return reportError("Create score meter", "Component capacity exceeded");

    Progress progress;
    bool paused = false;
    unsigned flash = 0, color = 0, menuTime = 0;
    while (!runtime.shouldQuit()) {
        const auto keys = runtime.input();
        if (keys.down(GameButton::Start)) paused = !paused;
        if (keys.down(GameButton::Square)) {
            auto result = runtime.saveGame(saveSlot, progress);
            if (!result) reportError("Save slot ALPHA03", result);
            color = result ? 0x7fffff : 0xff5252;
            flash = 60;
        }
        if (keys.down(GameButton::Triangle)) {
            auto result = runtime.loadGame(saveSlot, progress);
            if (!result) reportError("Load slot ALPHA03", result);
            color = result ? 0xffce72 : 0xff5252;
            flash = 60;
        }
        auto status = runtime.tick(dt, !paused, [&]() -> Status {
            auto* object = runtime.findObject(playerId);
            auto* pilot = object ? object->getComponent<Pilot>() : nullptr;
            if (!pilot) return fail("Missing glider");
            const auto& pos = object->transform().position;
            if (!paused) {
                if (auto step = collect(runtime, pos, *sound, progress); !step) return step;
                ++progress.tick;
            }
            if (!horizon(runtime, progress.tick, palette)) return fail("Cannot draw horizon");
            if (pilot->state && !runtime.draw().fill(int(pos.x)-36, int(pos.y)-2, 26, 3, 0x7fffff))
                return fail("Cannot draw trail");
            if (paused) {
                if (auto gem = drawGem(runtime, ++menuTime, palette); !gem) return gem;
            }
            meter->value = (progress.score % 11) / 10.f;
            pause->getComponent<UI::RectTransform>()->visible = paused;
            if (flash) {
                if (!runtime.overlay().fill(300, 10, 10, 4, color)) return fail("Cannot draw save indicator");
                --flash;
            }
            return {};
        });
        if (!status) return reportError("Glider frame", status);
    }
    return 0;
}
