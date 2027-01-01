#pragma once

#include "Visuals.hpp"
#include "scripts/cpp/Pilot.hpp"

namespace Glider {
using namespace Alpha::Engine;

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

alignas(4) inline unsigned char chime[64][16];

inline void makeChime() {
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

inline Status collect(Runtime& runtime, const Vec3& pos, Sound sound, Progress& progress) {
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

inline Result<unsigned> spawn(Runtime& runtime) {
    for (int i = 0; i < 6; ++i) {
        auto star = runtime.createObject("Star");
        if (!star) return fail(star.error());
        auto& object = **star;
        if (auto r = object.addComponent(Sprite{16, 0, 16, 16}); !r) return fail(r.error());
        if (auto r = object.addComponent(Starlight{.75f + .05f * i}); !r) return fail(r.error());
        if (auto r = object.addComponent(Drift{1 + (i & 1)}); !r) return fail(r.error());
        object.transform().position = {float(148 + i * 63), float(43 + i * 71 % 167)};
    }
    auto player = runtime.createObject("Glider");
    if (!player) return fail(player.error());
    auto& ship = **player;
    Drawable quad{.space = "screen", .shape = "quad", .width = 32, .height = 32};
    if (auto r = ship.addComponent(quad); !r) return fail(r.error());
    auto surface = ship.addComponent(Material::from(MaterialRef{material}));
    if (!surface) return fail(surface.error());
    (*surface)->scaleU = .5f;
    if (auto r = ship.addBehaviour("Pilot", "smooth"); !r) return fail(r.error());
    ship.transform().position = {70, 108};
    const auto caps = runtime.capabilities();
    if (!caps) return fail(caps.error());
    if (caps->lua) {
        if (auto r = ship.addBehaviour("Lua", "glide.lua"); !r) return fail(r.error());
    }
    return ship.id();
}

}
