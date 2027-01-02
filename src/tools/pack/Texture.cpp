#include "Pack.hpp"
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>
#include <Alpha/Contracts/PaletteRow.hpp>
#include <Alpha/Contracts/TextureBlocks.hpp>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#include <stb_image.h>

namespace pack {
namespace {
using Pixel = std::array<unsigned char, 4>;
struct Image {
    unsigned width = 0, height = 0;
    std::vector<Pixel> pixels;
    U32 tint = 0xffffff;
    std::vector<U32> colors;
};

U32 color(const Value& value, bool alpha = false) {
    auto& text = as<std::string>(value);
    U32 n{};
    if ((text.size() != 7 && !(alpha && text.size() == 9)) || text.front() != '#' ||
        std::from_chars(text.data() + 1, text.data() + text.size(), n, 16).ptr != text.data() + text.size())
        error("Invalid color " + text);
    return alpha && text.size() == 7 ? (n << 8) | 255 : n;
}

View character(View text, std::size_t& i) {
    auto begin = i;
    if ((unsigned char)text[i] < 128)
        ++i;
    else if (!consumeUtf8(text, i))
        error("Invalid palette key");
    return text.substr(begin, i - begin);
}

Image indexed(const Value& value) {
    fields(value, {"palette", "pixels", "tint", "colors"});
    std::map<View, Pixel> palette;
    for (auto& [key, v] : as<Object>(required(value, "palette"))) {
        std::size_t i = 0;
        if (key.empty() || character(key, i) != key) error("Expected single-character palette keys");
        U32 p = v.getIf<std::nullptr_t>() ? 0 : color(v, true);
        palette[key] = {std::uint8_t(p >> 24), std::uint8_t(p >> 16), std::uint8_t(p >> 8), std::uint8_t(p)};
    }
    Image image;
    auto& rows = as<Array>(required(value, "pixels"));
    if (rows.empty() || rows.size() > 256) error("Expected 1 to 256 rows");
    for (auto& row : rows) {
        auto& text = as<std::string>(row);
        unsigned width = 0;
        for (std::size_t i = 0; i < text.size();) {
            auto it = palette.find(character(text, i));
            if (it == palette.end()) error("Missing palette color");
            image.pixels.push_back(it->second);
            ++width;
        }
        if (!width || width > 256 || (image.width && width != image.width)) error("Invalid row width");
        image.width = width;
        ++image.height;
    }
    if (auto* tint = value.find("tint")) image.tint = color(*tint);
    if (auto* colors = value.find("colors"))
        for (auto& c : as<Array>(*colors))
            image.colors.push_back(color(c));
    return image;
}

// Separable Lanczos-3 on premultiplied RGBA avoids fringes at transparent edges.
void resize(Image& image, unsigned width, bool horizontal) {
    unsigned original = horizontal ? image.width : image.height;
    unsigned rows = horizontal ? image.height : image.width;
    if (width == original) return;
    double scale = double(original) / width;
    std::vector<Pixel> result(width * rows);
    auto sinc = [](double x) { return x == 0 ? 1.0 : std::sin(x) / x; };
    for (unsigned x = 0; x < width; ++x) {
        double center = (x + 0.5) * scale;
        int start = std::max(0, int(center - 3 * scale + 0.5));
        int end = std::min(int(original), int(center + 3 * scale + 0.5));
        std::vector<double> kernel;
        double weight = 0;
        for (int k = start; k < end; ++k) {
            double u = (k + 0.5 - center) / scale * std::numbers::pi;
            weight += kernel.emplace_back(sinc(u) * sinc(u / 3));
        }
        for (auto& c : kernel)
            c = std::round(c / weight * (1 << 22));
        for (unsigned y = 0; y < rows; ++y) {
            auto& p = result[horizontal ? y * width + x : x * rows + y];
            for (unsigned c = 0; c < 4; ++c) {
                double n = 0;
                for (int k = start; k < end; ++k)
                    n += kernel[k - start] * image.pixels[horizontal ? y * original + k : k * rows + y][c];
                p[c] = std::clamp(std::lround(n / (1 << 22)), 0l, 255l);
            }
        }
    }
    image.pixels.swap(result);
    (horizontal ? image.width : image.height) = width;
}

Image decode(const Bytes& data) {
    int w{}, h{}, channels{};
    auto* input = reinterpret_cast<const unsigned char*>(data.data());
    if (data.starts_with("ATX1")) {
        namespace levels = Alpha::Engine::texture_levels;
        const std::span file{input, data.size()};
        const auto layout = levels::validate(file);
        if (!layout) error("Invalid ATX1 texture");
        unsigned index{};
        while (levels::extent(std::max(layout.width, layout.height), index) > 256) ++index;
        Image image;
        image.width = levels::extent(layout.width,index);
        image.height = levels::extent(layout.height,index);
        image.pixels.resize(image.width * image.height);
        if (!levels::decodeLevel(layout, file, index,
                {reinterpret_cast<unsigned char*>(image.pixels.data()), image.pixels.size()*4}))
            error("Invalid ATX1 texture level");
        return image;
    }
    if (!stbi_info_from_memory(input, data.size(), &w, &h, &channels) || w <= 0 || h <= 0 ||
        std::uint64_t(w) * h > 178956970)
        error("Invalid image dimensions");
    auto* pixels = stbi_load_from_memory(input, data.size(), &w, &h, &channels, 4);
    if (!pixels) error("Invalid image");
    Image image;
    image.width = w;
    image.height = h;
    image.pixels.resize(w * h);
    std::memcpy(image.pixels.data(), pixels, image.pixels.size() * 4);
    stbi_image_free(pixels);
    if (std::max(w, h) > 256) {
        for (auto& p : image.pixels)
            for (int i = 0; i < 3; ++i)
                p[i] = (p[i] * p[3] + 127) / 255;
        auto side = [&](int n) { return std::max(1l, std::lround(256.0 * n / std::max(w, h))); };
        resize(image, side(w), true);
        resize(image, side(h), false);
        for (auto& p : image.pixels)
            if (p[3])
                for (int i = 0; i < 3; ++i)
                    p[i] = std::min(255, p[i] * 255 / p[3]);
    }
    return image;
}

void appendRows(Bytes& body, const Bytes& indices, const Alpha::Engine::detail::PaletteRow& row,
                unsigned width, unsigned height) {
    const unsigned stride = row.bytes(width);
    const auto start = body.size();
    body.resize(start + stride * height);
    auto* in = reinterpret_cast<const std::uint8_t*>(indices.data());
    auto* out = reinterpret_cast<std::uint8_t*>(body.data() + start);
    for (unsigned y = 0; y < height; ++y)
        row.pack(in + y * width, width, out + y * stride);
}
}

Bytes texture(const fs::path& file, bool png, bool ps1) {
    auto image = png ? decode(read(file)) : indexed(parse(file));
    Bytes body, palette, indices;
    for (auto c : image.colors)
        u32(body, c);
    std::map<Pixel, unsigned> table;
    for (auto& p : image.pixels) {
        if (ps1) {
            if (p[3] < 128)
                p = {};
            else {
                for (int i = 0; i < 3; ++i)
                    p[i] &= 248;
                p[3] = 255;
            }
        }
        auto [it, inserted] = table.emplace(p, table.size());
        if (inserted) palette.append(reinterpret_cast<const char*>(p.data()), 4);
        indices += char(it->second);
    }
    bool direct = ps1 && (table.size() > 256 || palette.size() + 2 >= indices.size());
    const Alpha::Engine::detail::PaletteRow row(table.size());
    const bool packed = ps1 && !direct && row.bytes(image.width) < image.width;
    if (direct) {
        for (auto [r, g, b, a] : image.pixels)
            u16(body, a ? 0x8000 | (r >> 3) | (g << 2) | (b << 7) : 0);
    } else if (table.size() <= 256) {
        u16(body, table.size());
        body += palette;
        if (packed) appendRows(body, indices, row, image.width, image.height);
        else body += indices;
    } else {
        u16(body, 0);
        body.append(reinterpret_cast<const char*>(image.pixels.data()), image.pixels.size() * 4);
    }
    Bytes result = direct ? "AMT1" : packed ? "AMT3" : "AMT2";
    u16(result, image.width);
    u16(result, image.height);
    U32 checksum = crc(body);
    u32(result, checksum ? checksum : 1);
    u32(result, image.tint);
    u32(result, image.colors.size());
    return result + body;
}
}
