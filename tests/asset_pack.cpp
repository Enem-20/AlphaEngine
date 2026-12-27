#include <Alpha/Engine/GameMaterial.hpp>
#include <filesystem>

using namespace Alpha::Engine;

int packFixture(std::string_view action);

static int compactRows(const char* archive) {
    GameAssets assets;
    GameMaterial<21> image;
    const char* key = "materials/rows.amaterial";
    if (!assets.open(archive) || !image.load(assets, key)) return 50;
    auto page = image.texture();
    if (page.width != 7 || page.height != 3 || !page.rgba) return 51;
    constexpr unsigned char expected[][4]{{248, 0, 0, 255}, {0, 248, 0, 255}, {}};
    for (unsigned i = 0; i < 21; ++i)
        if (std::memcmp(page.rgba + 4 * i, expected[i % 3], 4)) return 52;
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "rows") return compactRows(argv[2]);
    if (argc == 2) return packFixture(argv[1]);
    if (argc != 5) return 1;
    GameAssets assets;
    alignas(4) unsigned char out[10001]{};
    unsigned bytes = 0;
    if (assets.count() || assets.entry(0, nullptr, 0, bytes)) return 19;
    if (assets.open(nullptr) || assets.open(argv[3]) || assets.size("empty")) return 2;
    if (!assets.open(argv[1]) || assets.open(argv[1])) return 3;
    if (assets.count() != 169 || assets.entry(assets.count(), nullptr, 0, bytes) ||
        assets.entry(~0u, nullptr, 0, bytes) || assets.entry(0, nullptr, 1, bytes)) return 20;
    char previous[64]{};
    for (unsigned i = 0; i < assets.count(); ++i) {
        char path[64];
        std::memset(path, '!', sizeof(path));
        auto length = assets.entry(i, nullptr, 0, bytes);
        if (!length || !*length || *length + 1 >= sizeof(path)) return 21;
        unsigned actual = ~0u;
        if (assets.entry(i, path, *length, actual) || actual != ~0u || path[0] != '!') return 22;
        auto copied = assets.entry(i, path, *length + 1, actual);
        if (!copied || *copied != *length || actual != bytes || path[*length] || path[*length + 1] != '!') return 23;
        auto size = assets.size(path);
        if (!size || *size != bytes || std::strlen(path) != *length) return 24;
        if (std::strcmp(previous, path) >= 0) return 29;
        std::memcpy(previous, path, *length + 1);
    }
    for (const char* missing : {"../empty", "graphics.json", "shaders/test.slang", "ignored.shade",
                                "media/test.material.json", "missing", ""})
        if (assets.size(missing)) return 4;
    const auto empty = assets.read("empty", out, 1);
    if (!empty || *empty || assets.read("empty", out, 1, 1) || assets.read("empty", nullptr, 1)) return 5;
    if (!assets.read("asset5458664af9f", out, 1) || out[0] != 'a' ||
        !assets.read("asset526efca37ae", out, 1) || out[0] != 'b') return 6;
    const auto material = assets.read("media/test.amaterial", out, sizeof(out));
    if (!material || *material != 43 || std::memcmp("AMT2", out, 4)) return 7;
    const auto key = std::filesystem::path("/media") / "./test.amaterial";
    GameMaterial<5> sprite;
    if (!sprite.load(assets, key) || sprite.tint() != 0xffffff || sprite.color(0)) return 30;
    const auto page = sprite.texture();
    const unsigned char expected[]{240,61,10,255, 0,0,0,0, 113,59,160,127, 0,0,0,128, 240,61,10,255};
    if (!page.valid() || page.width != 5 || page.height != 1 || page.pixels || !page.rgba ||
        std::memcmp(page.rgba, expected, sizeof(expected)) || GameMaterial<4>{}.load(assets, key)) return 31;
    DrawCommand quad[1];
    FrameEncoder encoder(quad, 1);
    encoder.begin(page);
    if (!encoder.draw({}, Sprite{.w=5, .h=1}) || encoder.frame().atlas.rgba != page.rgba) return 39;
    const std::uint16_t bgr[]{pixel(0xf03d0a), 0};
    TexturePage old{bgr, 2, 1, 1};
    encoder.begin(old);
    if (!encoder.draw({}, Sprite{.w=2, .h=1}) || encoder.frame().atlas.pixels != bgr) return 40;
    old.rgba = page.rgba;
    if (old.valid()) return 41;
    if (!assets.read(key, out, 4) || std::memcmp("AMT2", out, 4) || assets.size(key) != 43) return 32;
    if (sprite.load(assets, "media/invalid.amaterial") || sprite.texture().valid()) return 33;
    GameMaterial<289, 1> grid;
    if (!grid.load(assets, "media/old.amaterial") || grid.tint() != 0x88aa11 || grid.color(0) != 0x123456) return 34;
    const unsigned char legacy[]{247,57,8,255, 0,0,0,0};
    if (!grid.texture().valid() || !grid.texture().rgba || std::memcmp(grid.texture().rgba, legacy, 8)) return 35;
    for (const auto path : {"media/grid16.amaterial", "media/grid17.amaterial"}) {
        if (!grid.load(assets, path) || grid.tint() != 0x8080ff || grid.color(0) != 0x55aa00) return 36;
        const auto texture = grid.texture();
        if (!texture.valid() || !texture.rgba) return 37;
        for (unsigned i = 0; i < texture.width * texture.height; ++i) {
            const auto* p = texture.rgba + i * 4;
            if (p[0] || p[1] != (i >> 8) || p[2] != (i & 255) || p[3] != 200) return 38;
        }
    }
    auto file = assets.stream("media/large.raw");
    if (!file || file->size() != 18001 || file->seek(18002)) return 8;
    unsigned received = 0;
    while (true) {
        auto n = file->read(out + 1, 5200);
        if (!n || *n > 5200) return 9;
        if (!*n) break;
        for (unsigned i = 0; i < *n; ++i) if (out[i + 1] != received++ % 251) return 10;
    }
    if (received != 18001 || file->position() != received) return 11;
    if (!file->seek(5000) || !file->read(out, sizeof(out))) return 12;
    for (unsigned i = 0; i < sizeof(out); ++i) if (out[i] != (i + 5000) % 251) return 12;
    auto last = assets.read("media/large.raw", out, sizeof(out), 18000);
    if (!last || *last != 1 || out[0] != 18000 % 251) return 13;
    assets.close();
    if (assets.count() || assets.entry(0, nullptr, 0, bytes)) return 25;
    if (file->seek(0) || !assets.open(argv[2]) || file->read(out, 1)) return 14;
    auto broken = assets.stream("media/large.raw");
    if (!broken || !broken->seek(10000) || broken->read(out, 1) || broken->position() != 10000) return 15;
    if (!broken->seek(5000) || broken->read(out, sizeof(out)) || broken->position() != 5000) return 16;
    if (!broken->seek(0) || !broken->read(out, 64)) return 17;
    for (unsigned i = 0; i < 64; ++i) if (out[i] != i) return 18;
    assets.close();
    if (!assets.open(argv[4])) return 26;
    for (unsigned i = 0; i < 5; ++i)
        if (assets.entry(i, nullptr, 0, bytes)) return 27;
    char path[64];
    if (assets.entry(5, path, sizeof(path), bytes) || assets.entry(6, path, sizeof(path), bytes)) return 28;
    if (assets.entry(7, nullptr, 0, bytes)) return 30;
}
