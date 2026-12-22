#pragma once

#include <Alpha/Engine/Game.hpp>

namespace Glider {
using namespace Alpha::Engine;

constexpr int width = 320, height = 240;
constexpr char material[] = "materials/glider.mat";

struct Starlight {
    static constexpr auto shader = "shaders/starlight.slang";
    static constexpr auto source = material;
    float brightness = 1.f;
};

constexpr Vec3 gem[]{{0,.46f,0}, {-.34f,-.23f,.19f}, {.34f,-.23f,.19f}, {0,-.23f,-.38f}};
constexpr unsigned faces[][3]{{0,1,2}, {0,2,3}, {0,3,1}, {1,3,2}};
struct Palette {
    unsigned shades[6]{};
};

inline Status drawGem(Runtime& runtime, unsigned time, const Palette& palette) {
    auto& meshes = runtime.meshes();
    Transform transform{};
    transform.position.y = 1.05f;
    transform.rotation.y = float((time * 3u) % 360u);
    if (auto status = meshes.begin(width, height); !status) return status;
    for (unsigned i = 0; i < 4; ++i)
        if (auto status = meshes.draw(transform, gem, faces[i], palette.shades[i]); !status) return status;
    return meshes.submit(runtime.overlay());
}

inline Status loadPalette(Runtime& runtime, Palette& palette) {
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

inline int wave(unsigned frame) {
    int t = frame & 127;
    return t < 64 ? t : 127 - t;
}

inline bool horizon(Runtime& runtime, unsigned frame, const Palette& palette) {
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
