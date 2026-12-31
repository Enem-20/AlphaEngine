#pragma once
#include <Alpha/Engine/MegaDrive.hpp>

namespace Alpha::Engine::MegaDrive {
// Actor positions and anchors are in screen pixels. Frames consist of two
// consecutive 16x16 hardware sprites sharing a palette and flip flags.
struct TileActor {
    unsigned id;
    short x, y, anchorX, anchorY;
    Word attributes, frames;

    bool draw(auto& layer, int atX, int atY, unsigned frame, bool left = false) const {
        if (frame >= frames) return false;
        const Word pattern = Word((attributes + frame * 8) | (left ? 0x800 : 0));
        return layer.sprite(atX - anchorX, atY - anchorY, pattern) &&
               layer.sprite(atX - anchorX, atY - anchorY + 16, Word(pattern + 4));
    }
};

struct TileScene2D {
    const Word* colors;
    const Tile* tiles;
    const Word* cells;
    const Byte* collision;
    const TileActor* actors;
    unsigned colorCount, tileCount, actorCount;
    short offsetX, offsetY;

    constexpr bool walkable(int x, int y) const {
        if (unsigned(x) >= columns * 8 || unsigned(y) >= rows * 8) return false;
        return !collision || !(collision[unsigned(y) * columns + unsigned(x) / 8] & (1u << (x & 7)));
    }
    void restore(unsigned x, unsigned y) const {
        if (x < columns && y < rows) cell(x, y, cells[y * columns + x]);
    }
    void upload() const {
        for (unsigned i = 0; i < colorCount; ++i) color(i, colors[i]);
        for (unsigned i = 0; i < tileCount; ++i) tile(i, tiles[i]);
        for (unsigned y = 0; y < rows; ++y)
            for (unsigned x = 0; x < columns; ++x) restore(x, y);
    }
};
}
