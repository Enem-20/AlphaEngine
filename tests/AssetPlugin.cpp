#include "TestAsset.hpp"
#include <Alpha/Engine/Module.hpp>
#include <charconv>

using namespace Alpha::Engine;

namespace {
Result<std::unique_ptr<Swatch>> decode(std::span<const std::byte> bytes) {
    if ((bytes.size() != 7 && bytes.size() != 9) || bytes.front() != std::byte{'#'})
        return fail("Expected #RRGGBB or #RRGGBBAA");

    auto color = std::make_unique<Swatch>();
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    for (std::size_t i = 0; i < bytes.size() / 2; ++i) {
        const auto* channel = text + 1 + 2 * i;
        const auto [end, error] = std::from_chars(channel, channel + 2, color->rgba[i], 16);
        if (error != std::errc{} || end != channel + 2) return fail("Invalid hex channel");
    }
    if constexpr (VERSION_ID == 2) {
        for (std::size_t i = 0; i < 3; ++i)
            color->rgba[i] = static_cast<std::uint8_t>((color->rgba[i] * color->rgba[3] + 127) / 255);
    }
    return color;
}

constexpr AssetModule assets{assetDecoder<decode>(".swatch", ".color")};
}
