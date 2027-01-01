#pragma once
#include <Alpha/Engine/GameDevice.hpp>

namespace Orbit {
using namespace Alpha::Engine::MegaDrive;

// Compiled into cartridge ROM. The 68000 only streams finished tiles to VRAM at boot.
namespace sky {
constexpr int distance(int a) { return a < 0 ? -a : a; }
constexpr int ridge(int x, int period) { return distance(x % (period * 2) - period); }
constexpr unsigned pixel(int x, int y) {
    const int noise = ((x * 773 + y * 8887) ^ (x * y * 937)) & 1023;
    const int h = y + ((x ^ y) & 1) * 4;
    unsigned ink = h < 34 ? 1 : h < 76 ? 2 : h < 106 ? 3 : h < 128 ? 4 : h < 142 ? 5 : 6;
    if (noise < 9 && y < 128) ink = noise < 2 ? 13 : 11;
    // The two halves of the tilted ring pass behind and in front of the planet.
    const int dx = x - 210, dy = y - 55, tilt = dy * 5 + dx;
    const int sphere = dx * dx + dy * dy;
    const int disc = dx * dx + tilt * tilt;
    const bool ring = (disc >= 1900 && disc < 2670) || (disc > 2810 && disc < 3030);
    if (sphere <= 1024) {
        int stripe = dy + (dx * dx / 165) + dx / 5;
        ink = stripe < -20 ? 8 : stripe < -16 ? 9 : stripe < -11 ? 8 :
              stripe < 0 ? 7 : stripe < 4 ? 6 : stripe < 7 ? 7 : stripe < 14 ? 5 : 4;
        if ((dx + 14) * (dx + 14) + (dy + 24) * (dy + 24) > 45 * 45) ink = 3;
        if (sphere > 908 && dy < 0) ink = 9;
    }
    if (ring && (sphere > 1024 || tilt > 0)) ink = tilt > 0 ? 9 : 7;
    // Distant crests, then closer ridges with small reflected highlights.
    int crest = 114 + ridge(x + 8, 31) / 2 + ridge(x + 35, 83) / 4 + ridge(x, 8) / 2;
    if (y >= crest) ink = y < crest + 2 && x % 11 < 8 ? 7 : 4;
    int near = 138 + ridge(x + 11, 63) / 3 + ridge(x + 26, 22) / 2 + ridge(x, 7) / 3;
    if (y >= near) ink = y < near + 2 && (x + 11) % 126 < 63 ? 10 : 2;
    if (y >= 148 + ridge(x + 34, 37) / 2 + ridge(x, 12)) ink = 1;
    return ink;
}
inline constexpr unsigned tileRows = 22;
struct Landscape {
    Tile patterns[columns * tileRows]{};
    constexpr Landscape() {
        for (int y = 0; y < 176; ++y) {
            for (int x = 0; x < 320; x += 8) {
                unsigned row = 0;
                for (int n = 0; n < 8; ++n) row = (row << 4) | pixel(x+n, y);
                patterns[y / 8 * columns + x / 8].rows[y % 8] = row;
            }
        }
    }
};
inline constexpr Landscape landscape{};
}

inline void drawSky() {
    constexpr Word colors[] = {0,0x202,0x422,0x642,0x846,0x868,0x88c,0x8ae,
                               0xace,0xcee,0xa64,0xea8,0xeca,0xeec};
    for (unsigned n = 0; n < sizeof colors / sizeof(*colors); ++n) color(16+n, colors[n]);
    // Validate the whole contiguous range once, before streaming it to VRAM.
    constexpr auto palette = TileMaterial::fromIndex(0, 1);
    constexpr unsigned first = 32;
    static_assert(first + columns * sky::tileRows <= 2048);
    unsigned id = first;
    for (unsigned y = 3; y < 3 + sky::tileRows; ++y)
        for (unsigned x = 0; x < columns; ++x, ++id) {
            tile(id, sky::landscape.patterns[id-first]);
            cell(x, y, Word(palette.attributes() | id));
        }
}
}
