#pragma once

#include <Alpha/Contracts/TextureLevels.hpp>
#include <algorithm>
#include <array>
#include <span>

namespace Alpha::Engine::texture_levels {
using Pixel = std::array<std::uint8_t, 4>;
using Block = std::array<Pixel, 16>;

constexpr unsigned read16(const std::uint8_t* p) { return p[0] | (unsigned(p[1]) << 8); }
constexpr unsigned read32(const std::uint8_t* p) { return read16(p) | (read16(p+2) << 16); }
constexpr unsigned checksum(std::span<const std::uint8_t> payload) {
    std::uint32_t value = 2166136261u;
    for (auto c : payload) value = (value ^ c) * 16777619u;
    return value;
}

// ATX1 integers are little endian. Headers may be inspected without allocating
// or decoding a full image (e.g. when compiling a world streaming budget).
struct Layout {
    unsigned width{}, height{}, count{}, rgba{}, size{};
    TextureEncoding encoding{};
    constexpr explicit operator bool() const noexcept { return count != 0; }
    constexpr unsigned storage() const noexcept {
        return size + (encoding == TextureEncoding::Rgba8 ? 0 : rgba);
    }
};
constexpr Layout inspect(std::span<const std::uint8_t> header) noexcept {
    if (header.size() < headerSize || read32(header.data()) != 0x31585441 || header[10] || header[11]) return {};
    const auto w = read16(header.data()+4), h = read16(header.data()+6);
    const auto encoding = static_cast<TextureEncoding>(header[8]);
    const auto count = levels(w,h);
    if (!w || !h || w > maxSide || h > maxSide || !valid(encoding) || header[9] != count) return {};
    const auto rgba = bytes(TextureEncoding::Rgba8,w,h);
    if (rgba > maxRgba) return {};
    return {w,h,count,rgba,offset(encoding,w,h,count),encoding};
}
constexpr Layout validate(std::span<const std::uint8_t> data) noexcept {
    const auto layout = inspect(data);
    if (!layout || data.size() != headerSize + layout.size ||
        checksum(data.subspan(headerSize)) != read32(data.data()+12)) return {};
    return layout;
}

constexpr Pixel rgb565(unsigned n) {
    const auto scale = [](unsigned v, unsigned bits) {
        return std::uint8_t((v << (8 - bits)) | (v >> (2 * bits - 8)));
    };
    return {scale(n >> 11, 5), scale((n >> 5) & 63, 6), scale(n & 31, 5), 255};
}

constexpr std::array<Pixel, 4> colors(unsigned a, unsigned b) {
    const auto x = rgb565(a), y = rgb565(b);
    std::array<Pixel, 4> result{x, y, x, y};
    for (unsigned i = 0; i < 3; ++i) {
        result[2][i] = (2 * x[i] + y[i]) / 3;
        result[3][i] = (x[i] + 2 * y[i]) / 3;
    }
    return result;
}

constexpr std::array<std::uint8_t, 8> alphas(std::uint8_t a, std::uint8_t b) {
    std::array<std::uint8_t, 8> result{a, b};
    for (int i = 1; i <= 6; ++i) result[i+1] = ((7-i) * a + i * b) / 7;
    return result;
}

// ETC2 RGB8 individual mode. Two RGB444 bases, one modifier table per half.
constexpr int modifiers[][4]{
    {2,8,-2,-8}, {5,17,-5,-17}, {9,29,-9,-29}, {13,42,-13,-42},
    {18,60,-18,-60}, {24,80,-24,-80}, {33,106,-33,-106}, {47,183,-47,-183}
};
constexpr Pixel shade(Pixel base, unsigned table, unsigned index) {
    for (int c = 0; c < 3; ++c)
        base[c] = std::uint8_t(std::clamp(base[c] + modifiers[table][index], 0, 255));
    return base;
}

inline bool unpack(const std::uint8_t* p, TextureEncoding encoding, Block& pixels) {
    if (encoding == TextureEncoding::Etc2) {
        if (p[3] & 2) return false;
        const unsigned selectors = (unsigned(p[4]) << 24) | (unsigned(p[5]) << 16) | (unsigned(p[6]) << 8) | p[7];
        for (unsigned i = 0; i < 16; ++i) {
            const unsigned x = i % 4, y = i / 4, k = 4*x+y;
            const unsigned side = (p[3] & 1 ? y : x) / 2;
            const unsigned table = (p[3] >> (side ? 2 : 5)) & 7;
            const unsigned index = ((selectors >> k) & 1) | ((selectors >> (k+15)) & 2);
            Pixel base{0,0,0,255};
            for (unsigned c = 0; c < 3; ++c) base[c] = 17 * ((p[c] >> (side ? 0 : 4)) & 15);
            pixels[i] = shade(base, table, index);
        }
        return true;
    }
    const auto* rgb = p + (encoding == TextureEncoding::Bc3 ? 8 : 0);
    if (read16(rgb) <= read16(rgb+2)) return false; // ATX1 always encodes four-color blocks.
    const auto palette = colors(read16(rgb), read16(rgb+2));
    const unsigned selectors = read32(rgb+4);
    for (unsigned i = 0; i < 16; ++i) pixels[i] = palette[(selectors >> (2*i)) & 3];
    if (encoding == TextureEncoding::Bc3) {
        if (p[0] < p[1]) return false;
        const auto alpha = alphas(p[0], p[1]);
        std::uint64_t indices{};
        for (unsigned i = 0; i < 6; ++i) indices |= std::uint64_t(p[i+2]) << (8*i);
        for (unsigned i = 0; i < 16; ++i) pixels[i][3] = alpha[(indices >> (3*i)) & 7];
    }
    return true;
}

inline bool decodeBlocks(std::span<const std::uint8_t> source, std::span<std::uint8_t> out,
                         TextureEncoding encoding, unsigned w, unsigned h) {
    if (!valid(encoding) || encoding == TextureEncoding::Rgba8 || !w || !h || w > maxSide || h > maxSide ||
        source.size() != bytes(encoding,w,h) || out.size() != bytes(TextureEncoding::Rgba8,w,h)) return false;
    const auto* current = source.data();
    Block block;
    for (unsigned y = 0; y < h; y += 4) for (unsigned x = 0; x < w; x += 4) {
        if (!unpack(current, encoding, block)) return false;
        current += blockSize(encoding);
        for (unsigned v = 0; v < 4 && y+v < h; ++v)
            for (unsigned u = 0; u < 4 && x+u < w; ++u)
                std::copy_n(block[4*v+u].data(), 4, out.data()+4*((y+v)*w+x+u));
    }
    return true;
}

inline bool decodeLevel(Layout layout, std::span<const std::uint8_t> file, unsigned index,
                        std::span<std::uint8_t> rgba) {
    if (index >= layout.count || file.size() != headerSize + layout.size) return false;
    const unsigned w = extent(layout.width,index), h = extent(layout.height,index);
    if (rgba.size() != bytes(TextureEncoding::Rgba8,w,h)) return false;
    const auto start = headerSize + offset(layout.encoding,layout.width,layout.height,index);
    const auto data = file.subspan(start,bytes(layout.encoding,w,h));
    if (layout.encoding != TextureEncoding::Rgba8) return decodeBlocks(data,rgba,layout.encoding,w,h);
    std::ranges::copy(data,rgba.begin());
    return true;
}
}
