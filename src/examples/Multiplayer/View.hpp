#pragma once

#include "Arena.hpp"
#include <Alpha/Engine/FixedUI.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <cstdio>
#include <filesystem>

namespace Arena {
inline Status openWindow(Runtime& runtime, const char* executable) {
    const auto modules = std::filesystem::absolute(executable).parent_path() / "modules";
    for (const auto* name : {"AlphaResources", "AlphaMaterial", "AlphaTexture", "AlphaModel", "AlphaRenderer"})
        if (auto s = runtime.loadModule(modules / (std::string(name) + ALPHA_MULTIPLAYER_MODULE_SUFFIX)); !s) return s;
    return {};
}

inline Game::Input controls(Runtime& runtime, unsigned view) {
    auto pad = runtime.input();
    pad.buttons |= runtime.input(1).buttons;
    auto axis = [&](GameButton plus, GameButton minus) {
        return static_cast<signed char>(127 * (int(pad.held(plus)) - int(pad.held(minus))));
    };
    auto window = runtime.windows().main();
    return {{axis(GameButton::Right, GameButton::Left), axis(GameButton::Down, GameButton::Up),
             pad.down(GameButton::Cross)}, window && window->isKeyPressed(Key::Q), view};
}

inline Status draw(Runtime& runtime, const Game& game, const Client& client) {
    auto window = runtime.windows().main();
    if (!window) return fail("Missing game window");
    const auto& stats = client.metrics();
    const int w = int(window->width().value_or(960)), h = int(window->height().value_or(540));
    if (!w || !h) return runtime.tick(seconds, false);
    const float scale = std::min(w / 22.f, h / 13.7f);
    auto& screen = runtime.draw();
    screen.begin();
    bool ok = screen.fill(0, 0, w, h, 0x101725);
    auto rect = [&](float x, float z, float dx, float dz, unsigned color) {
        ok &= screen.fill(int(w * .5f + (x - dx * .5f) * scale), int(h * .52f + (z - dz * .5f) * scale),
                          std::max(1, int(dx * scale)), std::max(1, int(dz * scale)), color);
    };
    rect(0, .12f, 20.2f, 10.25f, 0x35566b);
    rect(0, 0, 20.2f, 10.2f, 0x78c6ce);
    rect(0, 0, 20, 10, 0x193149);
    for (int i = -9; i <= 9; ++i) rect(float(i), 0, .04f, 10, 0x254058);
    for (int i = -4; i <= 4; ++i) rect(0, float(i), 20, .04f, 0x254058);
    for (int i = -4; i <= 4; ++i) rect(0, float(i), .08f, .55f, 0x558293);
    for (float side : {-1.f, 1.f}) {
        for (float end : {-1.f, 1.f}) {
            rect(9.5f * side, 4.95f * end, 1.2f, .23f, 0xe0faff);
            rect(9.95f * side, 4.5f * end, .23f, 1.2f, 0xe0faff);
        }
    }
    auto caption = [&](float x, float z, int unit, unsigned color, const char* format, auto... args) {
        UI::FixedText label;
        std::snprintf(label.text, sizeof(label.text), format, args...);
        auto fill = [&](UI::Pixels px, unsigned) { return screen.fill(px.x, px.y, px.width, px.height, color); };
        const int cx = int(w * .5f + x * scale), cy = int(h * .52f + z * scale);
        ok &= UI::fixed::caption(label, {cx - w / 2, cy - unit * 3, w, unit * 6}, unit, fill);
    };
    const int unit = std::max(1, int(scale / 12));
    caption(-9.12f, -6.1f, unit * 2, 0x53f2cd, "TAG");
    caption(-5.6f, -6.1f, unit, 0xffffff, "SCORE %02u", client.predicted().score.points);
    caption(3.45f, -6.1f, unit, 0xffb380, "%u IN VIEW", stats.peers);
    caption(8.85f, -6.1f, unit, 0x9ec5dd, "%.0f MS", stats.rttMs);
    caption(0, 5.85f, unit, 0x9ec5dd, "WASD MOVE    SPACE JUMP    Q TAG    R RECONNECT");
    if (const auto* world = client.world()) {
        // Draw the plate below the patrolling NPC even when they overlap.
        for (unsigned i = world->count; i; --i) {
            const auto* replica = client.findWorld(runtime, world->entities[i - 1].id);
            if (!replica) return fail("Missing visible arena object");
            auto rendered = Net::Projection<ObjectState>::capture(*replica);
            if (!rendered) return fail(rendered.error());
            const auto& obj = *rendered;
            const auto p = obj.pose.position;
            if (obj.signal.kind == Signal::Kind::Plate) {
                rect(p.x, p.z, 1.5f, .72f, 0x0f1b2b);
                rect(p.x, p.z, 1.42f, .64f, obj.signal.active ? 0xffe36b : 0x59809c);
                rect(p.x, p.z, 1.16f, .42f, obj.signal.active ? 0xbc8335 : 0x234260);
            } else {
                rect(p.x, p.z, .86f, .22f, 0x0f1b2b);
                rect(p.x, p.z - .37f, .76f, .56f, 0xffdc77);
                rect(p.x, p.z - .44f, .56f, .25f, 0x0f1b2b);
                rect(p.x + (obj.signal.active ? .16f : -.16f), p.z - .44f, .12f, .13f, 0xffffff);
            }
        }
    }
    if (const auto* visible = client.latest()) {
        for (unsigned i = 0; i < visible->count; ++i) {
            const auto id = visible->entities[i].id;
            const auto* object = client.find(runtime, id);
            if (!object) return fail("Missing visible player");
            auto state = Net::Projection<Game::State>::capture(*object);
            if (!state) return fail(state.error());
            Animation::Pose pose[2];
            if (!game.character.sample(state->character, pose)) return fail("Cannot sample player");
            const bool local = visible->owner == id;
            const auto color = local ? 0x53f2cd : 0xff9262;
            const auto p = state->character.pose.position;
            const float x = p.x, y = p.z - pose[0].world.origin.y;
            const auto foot = pose[1].local.position;
            if (state->score.cooldown > 22) {
                for (unsigned j = 0; j < 36; ++j) {
                    const float radians = j * 10 * Levels::Basis::rad;
                    rect(x + 2.5f * std::cos(radians), p.z + 2.5f * std::sin(radians), .1f, .1f, color);
                }
            }
            rect(x, p.z + .05f, .83f, .21f, 0x0f1b2b);
            for (float leg : {-1.f, 1.f})
                rect(x + leg * .18f, y - foot.y - .09f + leg * foot.x, .23f, .31f, color);
            rect(x, y - .55f, .79f, .72f, 0x0b192a);
            rect(x, y - .56f, .66f, .62f, color);
            rect(x, y - .84f, .48f, .06f, 0xf0ffff);
            rect(x, y - .59f, .51f, .23f, 0x0e203c);
            rect(x + .1f, y - .62f, .17f, .056f, 0xffffff);
            if (local) {
                rect(x, y - 1.15f, .37f, .09f, 0xffffff);
                rect(x, y - 1.06f, .19f, .09f, 0xffffff);
            }
        }
    } else caption(0, 0, unit + 1, 0xffffff, "CONNECTING...");
    if (!ok) return fail("Cannot draw the arena");
    return runtime.tick(seconds, false);
}
} // namespace Arena
