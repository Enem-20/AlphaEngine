#include <png.h>
#include "../../contracts/IO.hpp"
#include <vector>

int main(int argc, char** argv) {
    int w, h;
    if (argc != 2 || !(Alpha::IO::in() >> w >> h) || w < 1 || h < 1 || w > 4096 || h > 4096)
        return 1;
    int side = 1;
    while (side < w || side < h)
        side *= 2;
    std::vector<unsigned char> data(side * side * 4);
    for (int i = 3; i < int(data.size()); i += 4)
        data[i] = 255;
    int x, y, height, type;
    while (Alpha::IO::in() >> x >> y >> height >> type) {
        if (x < 0 || x >= w || y < 0 || y >= h)
            return 2;
        int i = ((side - 1 - y) * side + x) * 4;
        data[i] = height;
        data[i + 1] = type;
    }
    auto write = [](const char* path, int width, int height, auto& pixels) {
        png_image image{};
        image.version = PNG_IMAGE_VERSION;
        image.width = width;
        image.height = height;
        image.format = PNG_FORMAT_RGBA;
        return png_image_write_to_file(&image, path, 0, pixels.data(), 0, nullptr);
    };
    return !Alpha::IO::in().eof() || !write(argv[1], side, side, data);
}
