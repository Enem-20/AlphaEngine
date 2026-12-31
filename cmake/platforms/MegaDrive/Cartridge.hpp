#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string_view>
#include <vector>

namespace Cartridge {
using Byte = std::uint8_t;
using Image = std::vector<Byte>;
using Error = const char*;
constexpr unsigned minSize = 0x20000, maxSize = 0x400000;
constexpr std::string_view signature = "SEGA MEGA DRIVE ";
constexpr Byte saveRam[]{'R', 'A', 0xf8, ' ', 0, 0x20, 0, 1, 0, 0x20, 0xff, 0xff};

inline Image load(const char* path) {
    std::unique_ptr<std::FILE, decltype(&std::fclose)> input(std::fopen(path, "rb"), std::fclose);
    if (!input || std::fseek(input.get(), 0, SEEK_END)) return {};
    const auto size = std::ftell(input.get());
    if (size <= 0 || size > maxSize) return {};
    Image image(static_cast<std::size_t>(size));
    if (std::fseek(input.get(), 0, SEEK_SET) ||
        std::fread(image.data(), 1, image.size(), input.get()) != image.size()) return {};
    return image;
}

inline unsigned read(const Image& image, unsigned offset, unsigned count = 4) {
    unsigned value = 0;
    for (unsigned i = 0; i < count; ++i) value = (value << 8) | image[offset + i];
    return value;
}

inline void write(Image& image, unsigned offset, unsigned value, unsigned count = 4) {
    while (count) {
        image[offset + --count] = Byte(value);
        value >>= 8;
    }
}

inline unsigned checksum(const Image& image) {
    unsigned sum = 0;
    for (std::size_t i = 512; i + 1 < image.size(); i += 2)
        sum += (unsigned(image[i]) << 8) | image[i + 1];
    return sum & 0xffff;
}

inline Error verify(const Image& image) {
    const auto size = image.size();
    if (size < minSize || size > maxSize || (size & (size - 1)))
        return "Expected a 128 KiB to 4 MiB power-of-two ROM";
    if (!std::equal(signature.begin(), signature.end(), image.begin() + 256))
        return "Invalid cartridge signature";
    auto stack = read(image, 0);
    if (stack <= 0xff0000 || stack > 0xfffffe || (stack & 1) || read(image, 4) != 512)
        return "Invalid initial stack or reset vector";
    for (unsigned i = 4; i < 256; i += 4) {
        const auto offset = read(image, i);
        if (offset < 512 || offset >= size || (offset & 1)) return "Exception vector outside ROM";
    }
    if (read(image, 0x1a0) || read(image, 0x1a4) != size - 1 ||
        read(image, 0x1a8) != 0xff0000 || read(image, 0x1ac) != 0xffffff)
        return "Invalid ROM or RAM bounds";
    const auto ram = image.begin() + 0x1b0;
    if (!std::all_of(ram, ram + 12, [](Byte b) { return b == ' '; }) &&
        (size > 0x200000 || !std::equal(std::begin(saveRam), std::end(saveRam), ram)))
        return "Invalid SRAM bounds or RAM overlaps ROM";
    if (read(image, 0x18e, 2) != checksum(image)) return "Incorrect ROM checksum";
    return nullptr;
}

inline Error pack(Image& image, std::string_view title, bool sram = false) {
    if (image.size() <= 512 || image.size() > maxSize ||
        std::any_of(image.begin() + 256, image.begin() + 512, [](Byte b) { return b != 0; }))
        return "Invalid linker layout or ROM too large";
    if (title.size() > 48 || title.find_first_not_of(' ') == title.npos ||
        std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32 || c > 126; }))
        return "Supply a title of 1 to 48 printable ASCII characters";
    unsigned size = minSize;
    while (size < image.size()) size *= 2;
    image.resize(size, 0xff);
    std::fill(image.begin() + 256, image.begin() + 512, ' ');
    auto label = [&](unsigned offset, std::string_view text) {
        for (char c : text) image[offset++] = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
    };
    label(0x100, signature);
    label(0x120, title);
    label(0x150, title);
    label(0x180, "GM 00000000-00");
    write(image, 0x18e, checksum(image), 2);
    label(0x190, "J");
    write(image, 0x1a0, 0);
    write(image, 0x1a4, size - 1);
    write(image, 0x1a8, 0xff0000);
    write(image, 0x1ac, 0xffffff);
    if (sram) std::copy(std::begin(saveRam), std::end(saveRam), image.begin() + 0x1b0);
    label(0x1f0, "JUE");
    return verify(image);
}
}
