#include <Alpha/Engine/Game.hpp>
#include "scripts/cpp/Pilot.hpp"

using namespace Alpha::Engine;

namespace {
constexpr int width = 320, height = 240;
constexpr float dt = 1.f / 60.f;
constexpr char saveSlot[] = "ALPHA03";
constexpr char material[] = "materials/glider.mat";

struct Starlight {
    static constexpr auto shader = "shaders/starlight.slang";
    static constexpr auto source = material;
    float brightness = 1.f;
};

struct Drift {
    static constexpr auto type = "Glider.Drift.v1";
    static constexpr bool saveState = true;
    int speed{};
    void Update(ScriptContext& self, float) {
        self.transform().position.x -= speed;
    }
};

struct Progress {
    static constexpr auto type = "Glider.Progress.v2";
    unsigned score{}, tick{};
};

constexpr Vec3 gem[]{{0,.46f,0}, {-.34f,-.23f,.19f}, {.34f,-.23f,.19f}, {0,-.23f,-.38f}};
constexpr unsigned faces[][3]{{0,1,2}, {0,2,3}, {0,3,1}, {1,3,2}};
struct Palette {
    unsigned shades[6]{};
};

Status drawGem(Runtime& runtime, unsigned time, const Palette& palette) {
    auto& meshes = runtime.meshes();
    Transform transform{};
    transform.position.y = 1.05f;
    transform.rotation.y = float((time * 3u) % 360u);
    if (auto status = meshes.begin(width, height); !status) return status;
    for (unsigned i = 0; i < 4; ++i)
        if (auto status = meshes.draw(transform, gem, faces[i], palette.shades[i]); !status) return status;
    return meshes.submit(runtime.overlay());
}

alignas(4) unsigned char chime[64][16];

Status loadPalette(Runtime& runtime, Palette& palette) {
    namespace atlas = GameMaterials::gliderMaterial;
    auto loaded = runtime.resources().load<atlas::Type>(atlas::path);
    if (!loaded) return fail(loaded.error());
    for (unsigned i = 0; i < 6; ++i) {
        auto color = (*loaded)->color(i);
        if (!color) return fail(color.error());
        palette.shades[i] = *color;
    }
    return {};
}

void makeChime() {
    for (int block = 0; block < 64; ++block) {
        chime[block][0] = 2 + block / 9;
        chime[block][1] = block == 63 ? 1 : 0;
        for (int i = 0; i < 28; ++i) {
            int phase = i * (block < 20 ? 1 : 2) % 28;
            int sample = phase < 14 ? phase - 7 : 21 - phase;
            chime[block][2 + i / 2] |= (sample & 15) << (4 * (i & 1));
        }
    }
}

Status collect(Runtime& runtime, const Vec3& pos, Sound sound, Progress& progress) {
    if (runtime.input().down(GameButton::Cross)) {
        if (auto status = runtime.audio().play(sound, 11025); !status) return status;
    }
    Status playback;
    runtime.each<Transform, Drift>([&](Transform& t, Drift&) {
        auto& p = t.position;
        if (p.x + 20 >= pos.x && p.x < pos.x + 22 && p.y + 16 >= pos.y && p.y < pos.y + 7) {
            if (playback) playback = runtime.audio().play(sound, 17500 + (progress.score % 5) * 1600);
            ++progress.score;
            p.x = -12;
        }
        if (p.x < -8) {
            p.x = width + 20;
            p.y = 34 + (int(p.y) + 83) % 178;
        }
    });
    return playback;
}

int wave(unsigned frame) {
    int t = frame & 127;
    return t < 64 ? t : 127 - t;
}

bool horizon(Runtime& runtime, unsigned frame, const Palette& palette) {
    auto& render = runtime.draw();
    constexpr unsigned sky[]{0x130f30, 0x201743, 0x2e2055, 0x402960, 0x593067, 0x783765,
                             0xa0476b, 0xc25470, 0xe46b70, 0xfa8e69, 0xffae74, 0xffcb83};
    for (int i = 0; i < 12; ++i)
        if (!render.fill(0, 12 * i, width, 12, sky[i])) return false;
    for (int i = 0; i < 23; ++i) {
        const int x = (i * 131 - int(frame >> 2)) & 511;
        if (!render.fill(x, 7 + (i * 19) % 69, 1, 1, wave(frame + i * 4) < 30 ? 0xe6dafa : 0x9895d2)) return false;
    }
    for (int y = -28; y <= 28; y += 2) {
        int w = 28;
        while (w * w + y * y > 784) --w;
        if (w && !render.fill(229 - w, 102 + y, w * 2, y > 4 ? 1 : 2, y < 0 ? 0xffe999 : 0xffcb79)) return false;
    }
    for (int layer = 0; layer < 2; ++layer) {
        for (int x = 0; x < width + 8; x += 8) {
            const unsigned shift = frame >> (3 - layer);
            const int rise = wave(x + (shift & ~7u) + layer * 73) * (2 - layer) / 3;
            if (!render.fill(x - int(shift & 7), 140 - rise, 8, 5 + rise, layer ? 0x231f4b : 0x673163)) return false;
        }
    }
    if (!render.fill(0, 144, width, 96, palette.shades[4])) return false;
    for (int i = 0; i < 42; ++i) {
        const int x = (i * 77u - frame * (1 + (i & 1))) & 511u;
        if (!render.fill(x, 147 + (i * 13) % 92, 8 + i % 27, 2, palette.shades[5])) return false;
    }
    for (int i = 0; i < 15; ++i) {
        int w = 8 + wave(frame + 43 * i) / 3;
        if (!render.fill(229 - w, 145 + i * 5, w * 2, 2, i < 6 ? 0xdf706a : 0x955373)) return false;
    }
    return true;
}

}

int Alpha::Engine::runGame(Runtime& runtime) {
    Palette palette;
    if (!runtime.jobs().invokeAll([&] { return loadPalette(runtime, palette); }, makeChime)) return 1;
    const auto ping = runtime.audio().uploadSound(chime, sizeof(chime));
    if (!ping || !runtime.resources().add("ping", *ping)) return 2;
    auto sound = runtime.resources().load<Sound>("ping");
    if (!sound) return 3;

    for (int i = 0; i < 6; ++i) {
        auto star = runtime.createObject("Star");
        if (!star || !(*star)->addComponent(Sprite{16, 0, 16, 16}) ||
            !(*star)->addComponent(Starlight{.75f + .05f * i}) ||
            !(*star)->addComponent(Drift{1 + (i & 1)})) return 4;
        (*star)->transform().position = {float(148 + i * 63), float(43 + i * 71 % 167)};
    }
    auto player = runtime.createObject("Glider");
    if (!player || !(*player)->addComponent(Drawable{.space = "screen", .shape = "quad", .width = 32, .height = 32}) ||
        !(*player)->addComponent(Material{.source = material, .scaleU = .5f}) ||
        !(*player)->addBehaviour("Pilot", "smooth")) return 5;
    const auto playerId = (*player)->id();
    (*player)->transform().position = {70, 108};
    const auto caps = runtime.capabilities();
    if (!caps || (caps->lua && !(*player)->addBehaviour("Lua", "glide.lua"))) return 6;

    auto* score = runtime.ui().createObject();
    auto* pause = runtime.ui().createObject();
    if (!score || !pause || !score->addComponent(UI::RectTransform{.x=10, .y=10, .width=90, .height=4}) ||
        !pause->addComponent(UI::RectTransform{.x=115, .y=35, .width=90, .height=20, .visible=false}) ||
        !pause->addComponent(UI::Label{"PAUSE", 15})) return 7;
    auto* meter = score->addComponent(UI::ProgressBar{0, 0x57497aff, 0xffce72ff});
    if (!meter) return 8;

    Progress progress;
    bool paused = false;
    unsigned flash = 0, color = 0, menuTime = 0;
    while (!runtime.shouldQuit()) {
        const auto keys = runtime.input();
        if (keys.down(GameButton::Start)) paused = !paused;
        if (keys.down(GameButton::Square)) {
            color = runtime.saveGame(saveSlot, progress) ? 0x7fffff : 0xff5252;
            flash = 60;
        }
        if (keys.down(GameButton::Triangle)) {
            color = runtime.loadGame(saveSlot, progress) ? 0xffce72 : 0xff5252;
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
        if (!status) return 9;
    }
    return 0;
}
