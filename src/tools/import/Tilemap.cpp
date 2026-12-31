#include <png.h>
#include <algorithm>
#include "../../contracts/IO.hpp"
#include <vector>

int main(int argc, char** argv) {
    int columns, rows, size;
    if (argc != 3 || !(Alpha::IO::in() >> columns >> rows >> size) || size <= 0 || size > 256 ||
        columns > 8192 / size || rows > 8192 / size || columns < 1 || rows < 1 || columns > 256 || rows > 256)
        return 1;
    png_image atlas{};
    atlas.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&atlas, argv[1]))
        return 2;
    atlas.format = PNG_FORMAT_RGBA;
    std::vector<unsigned char> pixels(PNG_IMAGE_SIZE(atlas));
    if (!png_image_finish_read(&atlas, nullptr, pixels.data(), 0, nullptr))
        return 3;
    png_image layer{};
    layer.version = PNG_IMAGE_VERSION;
    layer.format = PNG_FORMAT_RGBA;
    layer.width = columns * size;
    layer.height = rows * size;
    std::vector<unsigned char> tiles(PNG_IMAGE_SIZE(layer));
    int x, y, u, v;
    unsigned tint[4];
    while (Alpha::IO::in() >> x >> y >> u >> v >> tint[0] >> tint[1] >> tint[2] >> tint[3]) {
        bool solid = u == -1 && v == -1;
        if (*std::max_element(tint, tint + 4) > 255)
            return 4;
        if (x < 0 || y < 0 || x >= columns || y >= rows ||
            (!solid &&
             (u < 0 || v < 0 || unsigned(u) + size > atlas.width || unsigned(v) + size > atlas.height)))
            return 4;
        for (int line = 0; line < size; ++line) {
            size_t from = solid ? 0 : (size_t(atlas.height - v - size + line) * atlas.width + u) * 4;
            auto to = (((rows - y - 1) * size + line) * layer.width + x * size) * 4;
            for (int i = 0; i < size * 4; ++i) {
                unsigned channel = solid ? 255 : pixels[from + i];
                tiles[to + i] = (channel * tint[i % 4] + 127) / 255;
            }
        }
    }
    if (!Alpha::IO::in().eof() || !png_image_write_to_file(&layer, argv[2], 0, tiles.data(), 0, nullptr))
        return 5;
}
