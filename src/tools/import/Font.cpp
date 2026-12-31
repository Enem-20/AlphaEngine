#include <ft2build.h>
#include FT_FREETYPE_H
#include <png.h>
#include <algorithm>
#include <cstdint>
#include "../../contracts/IO.hpp"
#include <filesystem>
#include <vector>

bool write(const char* path, int width, int height, const unsigned char* data) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = width;
    image.height = height;
    image.format = PNG_FORMAT_RGBA;
    return png_image_write_to_file(&image, path, 0, data, 0, nullptr);
}

int main(int argc, char** argv) {
    if (argc == 3) {
        long offset{};
        if (!(Alpha::IO::in() >> offset) || offset < 0) return 1;
        Alpha::IO::InputFile source(argv[1], Alpha::IO::binary);
        source.seekg(offset);
        unsigned char pixels[32 * 32 * 4];
        for (int y = 31; y >= 0; --y)
            source.read(reinterpret_cast<char*>(pixels + 128 * y), 128);
        return !(source && write(argv[2], 32, 32, pixels));
    }
    FT_Library library;
    FT_Face face;
    if (argc != 4 || FT_Init_FreeType(&library) || FT_New_Face(library, argv[1], 0, &face) ||
        FT_Set_Pixel_Sizes(face, 0, 36))
        return 1;
    std::vector<unsigned char> image(512 * 512 * 4, 255);
    for (unsigned n = 3; n < image.size(); n += 4)
        image[n] = 0;
    Alpha::IO::Writer metrics;
    unsigned count{};
    int x = 2, y = 2, height = 0;
    for (int code = 32; code < 8600; ++code) {
        if (code > 126 && code != 171 && code != 187 && (code < 1024 || code > 1119) &&
            (code < 8208 || code > 8230))
            continue;
        if (!FT_Get_Char_Index(face, code) || FT_Load_Char(face, code, FT_LOAD_RENDER))
            continue;
        const auto g = face->glyph;
        auto& b = g->bitmap;
        if (x + b.width >= 510) {
            y += height + 4;
            x = 2;
            height = 0;
        }
        if (y + b.rows >= 512)
            return 2;
        for (unsigned j = 0; j < b.rows; ++j)
            for (unsigned i = 0; i < b.width; ++i)
                image[((y + j) * 512 + x + i) * 4 + 3] = b.buffer[j * b.pitch + i];
        metrics << "char id=" << code << " x=" << x << " y=" << y << " width=" << b.width
                << " height=" << b.rows << " xoffset=" << g->bitmap_left << " yoffset=" << 33 - g->bitmap_top
                << " xadvance=" << g->advance.x / 64 << " page=0 chnl=15\n";
        ++count;
        x += b.width + 4;
        height = std::max(height, int(b.rows));
    }
    Alpha::IO::OutputFile output(argv[3]);
    output << "info face=\"" << face->family_name << "\" size=36 unicode=1\n"
           << "common lineHeight=41 base=33 scaleW=512 scaleH=512 pages=1 packed=0\npage id=0 file=\""
           << std::filesystem::path(argv[2]).filename().string() << "\"\nchars count=" << count << "\n"
           << metrics.str();
    FT_Done_Face(face);
    FT_Done_FreeType(library);
    return !output || !write(argv[2], 512, 512, image.data());
}
