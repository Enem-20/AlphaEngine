#pragma once
#include <Alpha/Engine/MegaDrive.hpp>

namespace Orbit {
using namespace Alpha::Engine::MegaDrive;
namespace panel {
struct Glyph {
    char letter;
    unsigned pixels;
};
constexpr Glyph glyphs[] = {
    {'A',0x699f9}, {'B',0xe9e9e}, {'C',0x78887}, {'D',0xe999e},
    {'E',0xf8e8f}, {'F',0xf8e88}, {'G',0x78b97}, {'H',0x99f99},
    {'I',0xe444e}, {'L',0x8888f}, {'M',0x9ff99}, {'N',0x9db99},
    {'O',0x69996}, {'P',0xe9e88}, {'R',0xe9ea9}, {'S',0x7861e},
    {'T',0xe4444}, {'U',0x99996}, {'V',0x999a4}, {'-',0x00e00}
};
constexpr Tile character(unsigned bits, unsigned ink) {
    Tile t{};
    for (unsigned y = 0; y < 5; ++y)
        for (unsigned x = 0; x < 4; ++x)
            if (bits & (1u << (19 - 4*y - x))) t.rows[y+1] |= ink << (4*(5-x));
    return t;
}
inline void text(unsigned x, unsigned y, const char* message, unsigned ink) {
    for (; *message; ++message, ++x) {
        for (auto glyph : glyphs) {
            if (*message != glyph.letter) continue;
            const auto id = 912 + (y == 26 ? 40 : 0) + x;
            tile(id, character(glyph.pixels, ink));
            cell(x, y, Word(id));
            break;
        }
    }
}
}

inline void panelLayout() {
    using panel::text;
    text(1, 0, "ORBIT", 1);
    text(27, 0, "ALPHA ENGINE", 2);
    text(1, 26, "D-PAD", 1);
    text(7, 26, "MOVE", 2);
    text(14, 26, "B", 3);
    text(16, 26, "BOOST", 2);
    text(25, 26, "START", 1);
    text(31, 26, "RESET", 2);
}
}
