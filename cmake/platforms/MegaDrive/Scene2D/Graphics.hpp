#pragma once

// Single translation unit, host only. ROMs consume plain VDP words and rows.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

#define STBI_ONLY_PNG
#define STBI_NO_LINEAR
#define STBI_WINDOWS_UTF8
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#undef STB_IMAGE_IMPLEMENTATION

namespace Scene2D {
struct Color {
    unsigned char r{}, g{}, b{}, a{255};
};
static_assert(sizeof(Color) == 4);

struct Image {
    int width, height;
    std::vector<Color> pixels;

    static int area(int w, int h) {
        if (w <= 0 || h <= 0 || w > STBI_MAX_DIMENSIONS || h > STBI_MAX_DIMENSIONS)
            throw std::runtime_error("Expected image dimensions in 1..4096");
        return w * h;
    }
    Image(int w, int h, Color fill = {0,0,0,0}) : width(w), height(h), pixels(area(w,h), fill) {}
    void check() const {
        if (pixels.size() != unsigned(area(width,height))) throw std::runtime_error("Incomplete RGBA image");
    }
};

inline Image loadPng(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > (64u << 20)) throw std::runtime_error("PNG exceeds 64 MiB");
    int w{}, h{};
    const auto name = path.u8string();
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
        stbi_load(reinterpret_cast<const char*>(name.c_str()), &w, &h, nullptr, 4), stbi_image_free);
    if (!data) throw std::runtime_error("Cannot load PNG " + path.string());
    Image result(w, h);
    std::memcpy(result.pixels.data(), data.get(), result.pixels.size() * sizeof(Color));
    return result;
}

// Straight alpha compositing. Keep partial coverage until all layers are drawn.
inline Color over(Color dst, Color src, Color tint) {
    const auto modulate = [](unsigned a, unsigned b) { return (a * b + 127) / 255; };
    const unsigned a = modulate(src.a, tint.a);
    if (!a) return dst;
    const unsigned b = modulate(dst.a, 255 - a);
    const auto mix = [&](unsigned base, unsigned value, unsigned factor) {
        return static_cast<unsigned char>((base * b + modulate(value, factor) * a + (a + b) / 2) / (a + b));
    };
    return {mix(dst.r,src.r,tint.r), mix(dst.g,src.g,tint.g), mix(dst.b,src.b,tint.b),
            static_cast<unsigned char>(a + b)};
}

// Sample the centres of destination pixels, including on clipped atlas frames.
inline void draw(Image& dst, const Image& src, int x, int y, int width, int height,
                 Color tint = {255,255,255,255}, int frame = 0, int frames = 1) {
    dst.check();
    src.check();
    if (width <= 0 || height <= 0 || frame < 0 || frame >= frames || src.width % frames)
        throw std::runtime_error("Invalid destination rectangle or horizontal atlas frame");
    using Wide = std::int64_t;
    const int right = int(std::min<Wide>(dst.width, Wide(x) + width));
    const int bottom = int(std::min<Wide>(dst.height, Wide(y) + height));
    const int stride = src.width / frames;
    for (int j = std::max(0,y); j < bottom; ++j) {
        const auto row = ((Wide(j) - y) * 2 + 1) * src.height / (Wide(height) * 2);
        const auto offset = row * src.width + frame * stride;
        for (int i = std::max(0,x); i < right; ++i) {
            const auto column = ((Wide(i) - x) * 2 + 1) * stride / (Wide(width) * 2);
            auto& dest = dst.pixels[j * dst.width + i];
            dest = over(dest, src.pixels[offset + column], tint);
        }
    }
}

struct Graphics {
    using Tile = std::array<unsigned,8>;
    std::array<unsigned short,64> colors{};
    std::array<unsigned short,40 * 28> cells{};
    std::vector<Tile> tiles;
    unsigned spriteBase{};
};

namespace Quantize {
constexpr unsigned transparent = 512;
using Block = std::array<unsigned short,64>;
using Histogram = std::array<std::uint64_t,transparent + 1>;

// Reduce to 9-bit RGB with a small 2x2 ordered dither. The pattern repeats
// within every tile and animation frame, so it survives tile deduplication.
inline Block sample(const Image& image, int x, int y) {
    constexpr int threshold[]{64,149,191,106};
    Block result;
    for (int i = 0; i < 64; ++i) {
        const auto color = image.pixels[(y + i / 8) * image.width + x + i % 8];
        const auto channel = [=](int c) { return (c * 7 + threshold[(i & 1) + ((i >> 2) & 2)]) / 255; };
        const int rgb = channel(color.r) | channel(color.g) << 3 | channel(color.b) << 6;
        result[i] = static_cast<unsigned short>(color.a < 128 ? transparent : rgb);
    }
    return result;
}

constexpr unsigned distance(unsigned a, unsigned b) {
    const auto square = [=](int shift) {
        const int d = int((a >> shift) & 7) - int((b >> shift) & 7);
        return d * d;
    };
    return 3 * square(0) + 4 * square(3) + 2 * square(6);
}

struct Palette {
    std::array<unsigned,transparent + 1> error{};
    std::array<unsigned,transparent + 1> indices{};

    // Greedy weighted farthest point sampling, retaining rare, high-contrast
    // accents. Opaque black gets its own nonzero index.
    Palette(const Histogram& weights, unsigned short* output) {
        std::fill_n(error.begin(), transparent, 1);
        for (unsigned slot = 1; slot < 16; ++slot) {
            unsigned best{};
            std::uint64_t score{};
            for (unsigned i = 0; i < transparent; ++i) {
                const auto s = weights[i] * error[i] * error[i];
                if (s > score) {
                    score = s;
                    best = i;
                }
            }
            if (!score) break;
            const auto bgr = ((best & 7) << 1) | ((best & 56) << 2) | ((best & 448) << 3);
            output[slot] = static_cast<unsigned short>(bgr);
            for (unsigned i = 0; i < transparent; ++i) {
                const auto cost = distance(i,best);
                if (slot == 1 || cost < error[i]) {
                    error[i] = cost;
                    indices[i] = slot;
                }
            }
        }
    }
    Graphics::Tile encode(const Block& block) const {
        Graphics::Tile tile{};
        for (unsigned i = 0; i < 64; ++i) tile[i / 8] = (tile[i / 8] << 4) | indices[block[i]];
        return tile;
    }
};

// Store one pattern for all four orientations and across palette banks.
struct Patterns {
    using Tile = Graphics::Tile;
    std::map<Tile,unsigned short> known{{Tile{},0}};
    unsigned short add(std::vector<Tile>& tiles, const Tile& tile) {
        if (auto it = known.find(tile); it != known.end()) return it->second;
        const auto id = static_cast<unsigned short>(tiles.size());
        tiles.push_back(tile);
        known.emplace(tile, id);
        Tile copy = tile;
        std::reverse(copy.begin(), copy.end());
        known.emplace(copy, id | 0x1000);
        for (auto& row : copy) {
            unsigned reversed{};
            for (int i = 0; i < 8; ++i) {
                reversed = (reversed << 4) | (row & 15);
                row >>= 4;
            }
            row = reversed;
        }
        known.emplace(copy, id | 0x1800);
        std::reverse(copy.begin(), copy.end());
        known.emplace(copy, id | 0x0800);
        return id;
    }
};
}

inline Graphics convert(const Image& canvas, const std::vector<Image>& sprites = {}, unsigned backgroundPalettes = 2) {
    using namespace Quantize;
    constexpr unsigned capacity = 0xc000 / 32; // Plane A starts at C000.
    canvas.check();
    if (canvas.width != 320 || canvas.height != 224 || !backgroundPalettes || backgroundPalettes > 3)
        throw std::runtime_error("Expected 320x224 and 1..3 background palettes");
    if (sprites.size() >= capacity / 8) throw std::runtime_error("Sprite frames exceed pattern VRAM");
    Graphics result;
    std::vector<Block> blocks;
    blocks.reserve(result.cells.size());
    for (int y = 0; y < canvas.height; y += 8)
        for (int x = 0; x < canvas.width; x += 8)
            blocks.push_back(sample(canvas,x,y));

    // Each 8x8 cell can reference a single palette. Fit subsequent banks
    // to the cells with the greatest remaining error, including all of their
    // colours. A common shade may be needed in several banks.
    std::vector<unsigned> costs(blocks.size(),1);
    std::vector<Graphics::Tile> best(blocks.size());
    for (unsigned bank = 0; bank < backgroundPalettes; ++bank) {
        Histogram weights{};
        for (unsigned i = 0; i < blocks.size(); ++i)
            for (auto c : blocks[i]) weights[c] += costs[i];
        const Palette palette(weights, result.colors.data() + 16 * bank);
        bool exact = true;
        for (unsigned i = 0; i < blocks.size(); ++i) {
            unsigned cost{};
            for (auto c : blocks[i]) cost += palette.error[c];
            if (bank == 0 || cost < costs[i]) {
                costs[i] = cost;
                result.cells[i] = static_cast<unsigned short>(bank << 13);
                best[i] = palette.encode(blocks[i]);
            }
            if (costs[i]) exact = false;
        }
        if (exact) break;
    }
    Patterns patterns;
    result.tiles.emplace_back();
    for (unsigned i = 0; i < best.size(); ++i) result.cells[i] |= patterns.add(result.tiles, best[i]);

    result.spriteBase = unsigned(result.tiles.size());
    if (result.spriteBase + sprites.size() * 8 > capacity)
        throw std::runtime_error("Scene and sprite frames exceed pattern VRAM");
    blocks.clear();
    Histogram weights{};
    for (const auto& sprite : sprites) {
        sprite.check();
        if (sprite.width != 16 || sprite.height != 32) throw std::runtime_error("Expected a 16x32 sprite frame");
        // Top and bottom 16x16 hardware sprites, column-major within each.
        for (int y : {0,16}) for (int x : {0,8}) for (int row : {y,y+8}) {
            blocks.push_back(sample(sprite,x,row));
            for (auto c : blocks.back()) ++weights[c];
        }
    }
    const Palette spritePalette(weights, result.colors.data() + 16 * backgroundPalettes);
    for (const auto& block : blocks) result.tiles.push_back(spritePalette.encode(block));
    return result;
}
}
