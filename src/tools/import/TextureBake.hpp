#pragma once

#include <Alpha/Contracts/TextureBlocks.hpp>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Alpha::Engine::texture_levels {
namespace bake {
inline void put(std::uint8_t* dst, unsigned value, unsigned count) {
    for (unsigned i = 0; i < count; ++i) dst[i] = std::uint8_t(value >> (i*8));
}
constexpr unsigned rgbError(Pixel a, Pixel b) {
    unsigned sum{};
    for (unsigned i = 0; i < 3; ++i) {
        int d = a[i] - b[i];
        sum += unsigned(d*d);
    }
    return sum;
}
constexpr unsigned rgb565(Pixel p) {
    return ((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3);
}

inline void bc(std::uint8_t* dst, const Block& block, bool alpha) {
    if (alpha) {
        auto [lo, hi] = std::ranges::minmax_element(block, {}, [](auto p){ return p[3]; });
        dst[0] = (*hi)[3];
        dst[1] = (*lo)[3];
        const auto palette = alphas(dst[0], dst[1]);
        std::uint64_t indices{};
        for (unsigned i = 0; i < 16; ++i) {
            auto nearest = std::ranges::min_element(palette, {}, [&](int a) { return std::abs(a - block[i][3]); });
            indices |= std::uint64_t(nearest - palette.begin()) << (3*i);
        }
        for (unsigned i = 0; i < 6; ++i) dst[i+2] = std::uint8_t(indices >> (8*i));
        dst += 8;
    }
    // Pick the widest color pair. A component-wise box would turn a red/green
    // checkerboard into a black/yellow gradient.
    unsigned a = rgb565(block[0]), b = a, diameter{};
    for (unsigned i = 1; i < 16; ++i) for (unsigned j = 0; j < i; ++j) {
        const auto error = rgbError(block[i], block[j]);
        if (error <= diameter) continue;
        diameter = error;
        a = rgb565(block[i]);
        b = rgb565(block[j]);
    }
    if (a < b) std::swap(a,b);
    if (a == b) {
        if (b) --b;
        else ++a;
    }
    put(dst,a,2);
    put(dst+2,b,2);
    const auto palette = colors(a,b);
    unsigned selectors{};
    for (unsigned i = 0; i < 16; ++i) {
        auto nearest = std::ranges::min_element(palette, {}, [&](Pixel p) { return rgbError(p,block[i]); });
        selectors |= unsigned(nearest - palette.begin()) << (2*i);
    }
    put(dst+4,selectors,4);
}

inline void etc(std::uint8_t* dst, const Block& block) {
    unsigned best = ~0u;
    for (unsigned flip : {0u, 1u}) {
        std::uint8_t code[8]{};
        code[3] = std::uint8_t(flip);
        unsigned error{}, selectors{};
        for (unsigned side : {0u, 1u}) {
            const auto position = [&](unsigned i) {
                return flip ? 8*side+i : 4*(i/2)+2*side+(i%2);
            };
            Pixel base{0,0,0,255};
            for (unsigned c = 0; c < 3; ++c) {
                unsigned sum{};
                for (unsigned i = 0; i < 8; ++i) sum += block[position(i)][c];
                const auto v = (sum + 68) / 136;
                code[c] |= std::uint8_t(v << (side ? 0 : 4));
                base[c] = std::uint8_t(v * 17);
            }
            unsigned least = ~0u, bestTable{}, bestBits{};
            for (unsigned table = 0; table < 8; ++table) {
                std::array<Pixel,4> palette;
                for (unsigned i = 0; i < 4; ++i) palette[i] = shade(base,table,i);
                unsigned cost{}, bits{};
                for (unsigned i = 0; i < 8; ++i) {
                    unsigned at = position(i), bit = 4*(at%4)+at/4;
                    const auto score = [&](Pixel p) { return rgbError(p,block[at]); };
                    auto nearest = std::ranges::min_element(palette, {}, score);
                    const auto selector = unsigned(nearest - palette.begin());
                    cost += score(*nearest);
                    bits |= ((selector & 1) << bit) | ((selector & 2) << (bit+15));
                }
                if (cost < least) {
                    least = cost;
                    bestTable = table;
                    bestBits = bits;
                }
            }
            selectors |= bestBits;
            error += least;
            code[3] |= std::uint8_t(bestTable << (side ? 2 : 5));
        }
        if (error < best) {
            best = error;
            for (unsigned i = 0; i < 4; ++i) code[4+i] = std::uint8_t(selectors >> (24-i*8));
            std::memcpy(dst,code,8);
        }
    }
}

inline void encode(std::uint8_t* dst, std::span<const std::uint8_t> src, unsigned w, unsigned h,
                   TextureEncoding encoding) {
    if (encoding == TextureEncoding::Rgba8) {
        std::memcpy(dst,src.data(),src.size());
        return;
    }
    Block block;
    for (unsigned y = 0; y < h; y += 4) for (unsigned x = 0; x < w; x += 4) {
        for (unsigned v = 0; v < 4; ++v) for (unsigned u = 0; u < 4; ++u) {
            auto at = std::min(y+v,h-1)*w + std::min(x+u,w-1);
            std::memcpy(block[4*v+u].data(),src.data()+4*at,4);
        }
        if (encoding == TextureEncoding::Etc2) etc(dst,block);
        else bc(dst,block,encoding == TextureEncoding::Bc3);
        dst += blockSize(encoding);
    }
}

// Accumulate premultiplied color and divide by the total coverage. The integer
// intervals include every source texel, including the last row of an odd image.
inline std::vector<std::uint8_t> downsample(std::span<const std::uint8_t> src, unsigned w, unsigned h) {
    const auto dw = extent(w,1), dh = extent(h,1);
    std::vector<std::uint8_t> result(dw*dh*4);
    for (unsigned y = 0; y < dh; ++y) for (unsigned x = 0; x < dw; ++x) {
        unsigned rgb[3]{}, alpha{}, count{};
        for (unsigned j = y*h/dh; j < (y+1)*h/dh; ++j) for (unsigned i = x*w/dw; i < (x+1)*w/dw; ++i) {
            auto* pixel = src.data()+4*(j*w+i);
            alpha += pixel[3];
            for (unsigned c = 0; c < 3; ++c) rgb[c] += pixel[c]*pixel[3];
            ++count;
        }
        auto* out = result.data()+4*(y*dw+x);
        out[3] = std::uint8_t((alpha+count/2)/count);
        if (alpha) for (unsigned c = 0; c < 3; ++c) out[c] = std::uint8_t((rgb[c]+alpha/2)/alpha);
    }
    return result;
}

inline std::string texture(std::span<const std::uint8_t> rgba, unsigned w, unsigned h, TextureEncoding encoding) {
    if (!w || !h || w > maxSide || h > maxSide || !valid(encoding) || rgba.size() > maxRgba ||
        rgba.size() != bytes(TextureEncoding::Rgba8,w,h)) return {};
    if (encoding == TextureEncoding::Bc1 || encoding == TextureEncoding::Etc2)
        for (unsigned i = 3; i < rgba.size(); i += 4) if (rgba[i] != 255) {
            encoding = encoding == TextureEncoding::Bc1 ? TextureEncoding::Bc3 : TextureEncoding::Rgba8;
            break;
        }
    const auto count = levels(w,h);
    std::string result(headerSize + offset(encoding,w,h,count), '\0');
    auto* data = reinterpret_cast<std::uint8_t*>(result.data());
    std::memcpy(data,"ATX1",4);
    put(data+4,w,2);
    put(data+6,h,2);
    data[8] = static_cast<std::uint8_t>(encoding);
    data[9] = std::uint8_t(count);
    auto* out = data + headerSize;
    std::vector<std::uint8_t> level;
    for (unsigned i = 0; i < count; ++i) {
        encode(out,rgba,w,h,encoding);
        if (i+1 == count) break;
        out += bytes(encoding,w,h);
        level = downsample(rgba,w,h);
        rgba = level;
        w = extent(w,1);
        h = extent(h,1);
    }
    put(data+12, checksum({data+headerSize,result.size()-headerSize}), 4);
    return result;
}
}
}
