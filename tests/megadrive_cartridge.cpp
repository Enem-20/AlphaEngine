#include "../cmake/platforms/MegaDrive/Cartridge.hpp"
#include <cstdio>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (false)

int main(int argc, char** argv) {
    using namespace Cartridge;
    CHECK(argc == 2);
    const auto rom = load(argv[1]);
    CHECK(!verify(rom));
    unsigned sum = 0;
    for (unsigned i = 512; i < rom.size(); ++i) sum += unsigned(rom[i]) << (i % 2 ? 0 : 8);
    CHECK(read(rom, 398, 2) == (sum & 65535));
    CHECK(read(rom, 0x1b0) == 0x5241f820 && read(rom, 0x1b4) == 0x200001 && read(rom, 0x1b8) == 0x20ffff);
    for (int offset : {0, 7, 11, 256, 398, 416, 431, 547, int(rom.size() - 1), 0x1b0, 0x1b2, 0x1b7, 0x1bb}) {
        auto bad = rom;
        bad[offset] ^= 1;
        CHECK(verify(bad));
    }
    CHECK(verify(Image(rom.begin() + 1, rom.end())));
    auto raw = rom;
    CHECK(pack(raw, "Overwrite"));
    std::fill(raw.begin() + 256, raw.begin() + 512, 0);
    for (auto title : {"", " ", "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVW", "Title\n", "Игра"})
        CHECK(pack(raw, title));
    auto image = raw;
    CHECK(!pack(image, "alpha engine - orbit", true) && image == rom);
    image = raw;
    CHECK(!pack(image, "Without RAM") && read(image, 0x1b0) == 0x20202020);
    image = raw;
    image.push_back(1);
    CHECK(!pack(image, "Another title") && image.size() == rom.size() * 2);
    image = raw;
    image.resize(0x200001);
    CHECK(pack(image, "Overlap", true));
    image = raw;
    image.resize(0x400001);
    CHECK(pack(image, "Too large"));
    raw.resize(512);
    CHECK(pack(raw, "No entry point"));
    raw.push_back(0);
    CHECK(!pack(raw, "Tiny") && raw.size() == minSize);
}
