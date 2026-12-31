#include "Cartridge.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    using namespace Cartridge;
    const bool build = (argc == 5 || (argc == 6 && std::string_view(argv[5]) == "--sram")) &&
                       std::string_view(argv[1]) == "pack";
    if (!build && (argc != 3 || std::string_view(argv[1]) != "verify")) {
        std::fputs("Usage: pack input output title [--sram] | verify input\n", stderr);
        return 2;
    }
    auto image = load(argv[2]);
    if (auto error = build ? pack(image, argv[4], argc == 6) : verify(image)) {
        std::fprintf(stderr, "%s: %s\n", argv[2], error);
        return 1;
    }
    if (build) {
        auto* output = std::fopen(argv[3], "wb");
        const auto written = output ? std::fwrite(image.data(), 1, image.size(), output) : 0;
        if (!output || std::fclose(output) || written != image.size()) {
            std::fprintf(stderr, "Cannot write %s\n", argv[3]);
            return 1;
        }
    }
    std::printf("MC68000 ROM %zu bytes, checksum %04X\n", image.size(), checksum(image));
}
