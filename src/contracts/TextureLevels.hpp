#pragma once

#include <cstdint>

namespace Alpha::Engine {

enum class TextureEncoding : std::uint8_t { Rgba8, Bc1, Bc3, Etc2 };

namespace texture_levels {
constexpr unsigned maxSide = 16384;
constexpr unsigned maxRgba = 64u << 20;
constexpr unsigned headerSize = 16;
constexpr unsigned levels(unsigned w, unsigned h) noexcept {
    unsigned n{};
    for (auto side = w > h ? w : h; side; side >>= 1) ++n;
    return n;
}
constexpr unsigned extent(unsigned n, unsigned level) noexcept {
    return level < 32 && n >> level ? n >> level : 1;
}
constexpr unsigned blockSize(TextureEncoding encoding) noexcept {
    return encoding == TextureEncoding::Rgba8 ? 4 : encoding == TextureEncoding::Bc3 ? 16 : 8;
}
// Input dimensions are validated against maxSide before any size calculation.
constexpr unsigned bytes(TextureEncoding encoding, unsigned w, unsigned h) noexcept {
    if (encoding == TextureEncoding::Rgba8) return w * h * 4;
    return ((w + 3) / 4) * ((h + 3) / 4) * blockSize(encoding);
}
constexpr unsigned offset(TextureEncoding encoding, unsigned w, unsigned h, unsigned count) noexcept {
    unsigned sum{};
    for (unsigned i = 0; i < count; ++i) sum += bytes(encoding, extent(w, i), extent(h, i));
    return sum;
}
constexpr bool valid(TextureEncoding encoding) noexcept {
    return encoding == TextureEncoding::Rgba8 || encoding == TextureEncoding::Bc1 ||
           encoding == TextureEncoding::Bc3 || encoding == TextureEncoding::Etc2;
}
}
}
