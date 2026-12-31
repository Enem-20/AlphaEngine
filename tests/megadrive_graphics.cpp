#include "Graphics.hpp"
#include <climits>
#include <cstdio>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (false)

namespace {
using namespace Scene2D;
constexpr Color white{255,255,255}, red{255,0,0}, green{0,255,0}, blue{0,0,255};

bool rejected(auto&& convertInvalid) {
    try { convertInvalid(); }
    catch (const std::runtime_error&) { return true; }
    return false;
}
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const Image png = loadPng(argv[1]);
    CHECK(!png.pixels.empty());
    Image canvas(320,224);
    const auto blank = convert(canvas);
    CHECK(blank.tiles.size() == 1 && blank.tiles[0] == Graphics::Tile{});
    CHECK(std::all_of(blank.cells.begin(), blank.cells.end(), [](auto cell) { return cell == 0; }));

    // Clipping must not restart the source frame, even for large coordinates.
    Image atlas(2,1);
    atlas.pixels = {red,blue};
    draw(canvas, atlas, -1,0,2,1);
    CHECK(canvas.pixels[0].b == 255 && !canvas.pixels[1].a);
    draw(canvas, atlas, -1,0,2,1, white, 0,2);
    draw(canvas, atlas, -1,0,2,1, {255,255,255,128}, 1,2);
    draw(canvas, atlas, INT_MAX,INT_MAX,2,2);
    draw(canvas, atlas, INT_MIN,INT_MIN,INT_MAX,INT_MAX);
    CHECK(canvas.pixels[0].r == 127 && canvas.pixels[0].b == 128 && canvas.pixels[0].a == 255);

    // Four orientations, one stored pattern.
    canvas.pixels[0] = canvas.pixels[15] = canvas.pixels[16 + 7*320] = canvas.pixels[31 + 7*320] = white;
    const auto flips = convert(canvas);
    CHECK(flips.tiles.size() == 2 && flips.tiles[1][0] == 0x10000000 && flips.colors[1] == 0xeee);
    CHECK(flips.cells[0] == 1 && flips.cells[1] == 0x801 && flips.cells[2] == 0x1001 && flips.cells[3] == 0x1801);

    // Force two banks with sixteen distinct flat colours. Opaque black must
    // receive a nonzero index even though transparent pixels use CRAM word 0.
    for (int i = 0; i < 16; ++i) {
        Color shade{static_cast<unsigned char>(((i % 8) * 255 + 3) / 7), 0,
                    static_cast<unsigned char>(i < 8 ? 0 : 255)};
        draw(canvas, Image(1,1,shade), i * 8,0,8,8);
    }
    const auto banks = convert(canvas);
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned attr = banks.cells[i];
        const unsigned index = banks.tiles.at(attr & 0x7ff)[0] >> 28;
        CHECK(index && (attr >> 13) < 2);
        CHECK(banks.colors[(attr >> 13) * 16 + index] == (i % 8) * 2 + (i < 8 ? 0 : 0xe00));
    }

    // Each 16x32 frame is a linked pair of 16x16 hardware sprites. Even
    // blank patterns must be retained to keep column-major offsets stable.
    Image sprite(16,32);
    sprite.pixels[0] = red;
    sprite.pixels[16 * 8] = blue;
    sprite.pixels[8] = white;
    sprite.pixels[16 * 16] = green;
    const auto frames = convert(canvas, {sprite,sprite});
    CHECK(frames.cells == banks.cells && frames.spriteBase == banks.tiles.size());
    CHECK(frames.tiles.size() == frames.spriteBase + 16);
    for (unsigned start : {frames.spriteBase, frames.spriteBase + 8}) {
        auto color = [&](unsigned offset) { return frames.colors[32 + (frames.tiles[start + offset][0] >> 28)]; };
        CHECK(color(0) == 0xe && color(1) == 0xe00 && color(2) == 0xeee && color(4) == 0xe0);
    }
    draw(canvas, png, 0,0,320,224);
    const auto a = convert(canvas, {sprite}, 3);
    const auto b = convert(canvas, {sprite}, 3);
    CHECK(a.cells == b.cells && a.colors == b.colors && a.tiles == b.tiles);
    CHECK(a.colors[48 + (a.tiles[a.spriteBase][0] >> 28)] == 0xe);
    CHECK(rejected([&] { draw(canvas, atlas, 0,0,1,1, white, 0,0); }));
    CHECK(rejected([&] { draw(canvas, atlas, 0,0,1,1, white, 2,2); }));
    CHECK(rejected([&] { convert(canvas, {}, 4); }));
    CHECK(rejected([&] { convert(canvas, {atlas}); }));
    CHECK(rejected([&] { convert(canvas, std::vector<Image>(192,sprite)); }));
    canvas.pixels.pop_back();
    CHECK(rejected([&] { convert(canvas); }));
}
