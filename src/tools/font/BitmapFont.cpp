#include "../../modules/json/Utf8.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <png.h>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "../../contracts/IO.hpp"
#include <set>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
struct Glyph {
    unsigned code, index, width, height, x{}, y{};
};
// Terminal graphs use the eight-dot block even when the source face lacks it.
bool braille(unsigned code) { return code >= 0x2800 && code <= 0x28ff; }
bool dot(unsigned code, unsigned x, unsigned y, unsigned w, unsigned h) {
    constexpr unsigned bits[4][2]{{0, 3}, {1, 4}, {2, 5}, {6, 7}};
    const unsigned col = 2 * x / w, row = 4 * y / h;
    const unsigned size = std::max(1u, std::min(w / 3, h / 6));
    return (code & (1u << bits[row][col])) &&
           x - ((col * 2 + 1) * w / 4 - size / 2) < size &&
           y - ((row * 2 + 1) * h / 8 - size / 2) < size;
}
[[noreturn]] void fail(const char* reason) {
    std::fprintf(stderr, "AlphaBitmapFont: %s\n", reason);
    std::exit(1);
}
int number(std::string_view value, int max) {
    int n{};
    auto end = value.data() + value.size();
    auto result = std::from_chars(value.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end || n < 1 || n > max) fail("Invalid atlas size");
    return n;
}
void extra(std::set<unsigned>& codes, const char* file) {
    Alpha::IO::InputFile input(file, Alpha::IO::binary);
    if (!input) fail("Cannot open extra characters");
    std::string data = input.rest();
    for (std::size_t i = 0; i < data.size();) {
        auto start = i;
        unsigned c = static_cast<unsigned char>(data[i]);
        if (c < 128)
            ++i;
        else {
            if (!Alpha::Json::consumeUtf8(data, i)) fail("Invalid UTF-8");
            c &= 0x7fu >> (i - start);
            while (++start < i)
                c = (c << 6) | (data[start] & 63);
        }
        if (c >= 32 && (c < 127 || c > 159) && c != 0xfeff) codes.insert(c);
    }
}
}

int main(int argc, char** argv) {
    if (argc < 3 || fs::path(argv[2]).extension() != ".fnt")
        fail("FONT.ttf OUTPUT.fnt [--size 36] [--width 512] [--extra CHARS.txt] [--no-kerning] [--terminal]");
    unsigned size = 36, width = 512;
    bool kerning = true, terminal = false;
    std::set<unsigned> codes;
    for (unsigned c = 32; c <= 126; ++c)
        codes.insert(c);
    for (unsigned c = 0x400; c < 0x460; ++c)
        codes.insert(c);
    for (auto c : std::u32string_view(U"№₽…•–—«»©®™°×±÷→←↑↓↔↕▶·“”‘’"))
        codes.insert(c);
    for (int i = 3; i < argc; ++i) {
        std::string_view option(argv[i]);
        if (option == "--no-kerning")
            kerning = false;
        else if (option == "--terminal")
            terminal = true;
        else if (++i >= argc)
            fail("Missing option argument");
        else if (option == "--size")
            size = number(argv[i], 1024);
        else if (option == "--width")
            width = number(argv[i], 16384);
        else if (option == "--extra")
            extra(codes, argv[i]);
        else
            fail("Unknown option");
    }
    FT_Library lib{};
    FT_Face face{};
    if (FT_Init_FreeType(&lib) || FT_New_Face(lib, argv[1], 0, &face) || FT_Set_Pixel_Sizes(face, 0, size))
        fail("Cannot load font");
    if (terminal) {
        if (!FT_IS_FIXED_WIDTH(face)) fail("Terminal fonts must be monospaced");
        kerning = false;
        for (auto [first, last] : {std::pair{0xa0, 0x17f}, {0x370, 0x4ff}, {0x2000, 0x205f},
                                  {0x2190, 0x23ff}, {0x2500, 0x28ff}})
            for (int c = first; c <= last; ++c)
                if (braille(c) || FT_Get_Char_Index(face, c)) codes.insert(c);
    }
    const unsigned cell = face->size->metrics.max_advance / 64;
    const unsigned line = (face->size->metrics.ascender - face->size->metrics.descender) / 64;
    unsigned rasterWidth = size;
    auto render = [&](unsigned code, unsigned index) {
        // Leave a bearing between neighbouring operators at compact widths.
        // Box drawing, blocks and underscores must still join across cells.
        const bool join = code == '_' || (code >= 0x2500 && code <= 0x259f);
        const unsigned pixels = terminal && !join && size > 1 ? size - 1 : size;
        if (pixels != rasterWidth) {
            if (FT_Set_Pixel_Sizes(face, pixels, size)) fail("Cannot set glyph width");
            rasterWidth = pixels;
        }
        if (FT_Load_Glyph(face, index, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP) ||
            face->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY)
            fail("Cannot rasterize glyph");
        return face->glyph;
    };
    std::vector<Glyph> glyphs;
    for (auto code : codes) {
        auto index = FT_Get_Char_Index(face, code);
        if (terminal && braille(code)) {
            glyphs.push_back({code, index, cell, line});
            continue;
        }
        auto& bitmap = render(code, index)->bitmap;
        glyphs.push_back({code, index, bitmap.width, bitmap.rows});
    }
    std::stable_sort(glyphs.begin(), glyphs.end(), [](auto a, auto b) { return a.height > b.height; });
    unsigned x = 1, y = 1, row = 0;
    for (auto& g : glyphs) {
        if (g.width + 2 > width) fail("Glyph exceeds atlas width");
        if (x + g.width + 1 > width) {
            x = 1;
            y += row + 2;
            row = 0;
        }
        g.x = x;
        g.y = y;
        row = std::max(row, g.height);
        x += g.width + 2;
        if (y + row + 1 > 16384) fail("Too many glyphs for one atlas");
    }
    const auto height = y + row + 1;
    const auto base = face->size->metrics.ascender / 64;
    auto page = fs::path(argv[2]).replace_extension(".png");
    std::error_code ec;
    if (page.has_parent_path()) fs::create_directories(page.parent_path(), ec);
    if (ec) fail("Cannot create output directory");
    std::vector<png_byte> pixels(width * height * 4, 255);
    for (size_t i = 3; i < pixels.size(); i += 4)
        pixels[i] = 0;
    Alpha::IO::OutputFile out(argv[2]);
    if (!out) fail("Cannot write font descriptor");
    out << "info face=\"" << (face->family_name ? face->family_name : "") << "\" size=" << size << " unicode=1\n"
        << "common lineHeight=" << base - face->size->metrics.descender / 64 << " base=" << base << " scaleW=" << width
        << " scaleH=" << height << " pages=1 packed=0\npage id=0 file=\"" << page.filename().string()
        << "\"\nchars count=" << glyphs.size() << '\n';
    for (auto g : glyphs) {
        auto slot = terminal && braille(g.code) ? nullptr : render(g.code, g.index);
        for (unsigned j = 0; j < g.height; ++j) {
            const auto* row = slot ? slot->bitmap.buffer + std::ptrdiff_t(j) * slot->bitmap.pitch : nullptr;
            for (unsigned i = 0; i < g.width; ++i)
                pixels[4 * ((g.y + j) * width + g.x + i) + 3] = row ? row[i] : 255 * dot(g.code, i, j, g.width, g.height);
        }
        const auto advance = terminal ? cell : slot->advance.x / 64;
        out << "char id=" << g.code << " x=" << g.x << " y=" << g.y << " width=" << g.width << " height=" << g.height
            << " xoffset=" << (slot ? slot->bitmap_left : 0) << " yoffset=" << (slot ? base - slot->bitmap_top : 0)
            << " xadvance=" << advance << " page=0 chnl=15\n";
    }
    struct Pair {
        unsigned a, b;
        long delta;
    };
    std::vector<Pair> pairs;
    if (kerning && FT_HAS_KERNING(face)) {
        for (auto a : glyphs)
            for (auto b : glyphs) {
                FT_Vector delta{};
                if (FT_Get_Kerning(face, a.index, b.index, FT_KERNING_DEFAULT, &delta)) fail("Invalid kerning table");
                if (delta.x) pairs.push_back({a.code, b.code, delta.x / 64});
            }
    }
    out << "kernings count=" << pairs.size() << '\n';
    for (auto p : pairs)
        out << "kerning first=" << p.a << " second=" << p.b << " amount=" << p.delta << '\n';
    out.close();
    if (!out) fail("Cannot finish font descriptor");
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = width;
    image.height = height;
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_write_to_file(&image, page.string().c_str(), 0, pixels.data(), 0, nullptr)) fail(image.message);
    FT_Done_Face(face);
    FT_Done_FreeType(lib);
}
