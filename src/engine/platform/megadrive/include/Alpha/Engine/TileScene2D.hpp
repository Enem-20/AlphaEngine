#pragma once
#include <Alpha/Engine/MegaDrive.hpp>
#include <Alpha/Engine/SourceIndex.hpp>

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

// The source array is already in ROM. Bind the lookup to it at compile
// time, without extending TileScene2D or retaining an index per instance.
template<const auto& Actors>
struct TileActors {
    static constexpr auto index = makeSourceIndex<Actors>();
    static constexpr unsigned count = index.size;

    static constexpr const TileActor* find(unsigned sourceId) noexcept {
        if constexpr (index.kind == SourceLookup::Linear) {
            // A small loop can return the pointer already in the 68000's
            // address register, avoiding conversion back from a slot number.
            for (const auto& actor : Actors)
                if (actor.id && actor.id == sourceId) return &actor;
            return nullptr;
        } else {
            const auto slot = index.find(sourceId);
            return slot < count ? &Actors[slot] : nullptr;
        }
    }
    template<unsigned SourceId> static consteval const TileActor* find() noexcept {
        constexpr auto slot = staticSourceSlot<Actors>(SourceId);
        if constexpr (slot < count) return &Actors[slot];
        else return nullptr;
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
