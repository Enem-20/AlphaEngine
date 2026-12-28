#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#include <memory>
#include <string_view>

namespace Alpha::Engine::Authoring {
// Standalone RGBA8 decoding for revision blobs, without registering assets or touching the project.
struct DecodedImage {
    unsigned width{}, height{};
    std::shared_ptr<const std::uint8_t> pixels;
    const std::uint8_t* sample(unsigned x, unsigned y) const noexcept {
        return x < width && y < height ? pixels.get() + 4 * (y * width + x) : nullptr;
    }
};
Result<DecodedImage> decodeImage(std::string_view bytes, std::size_t maxRgbaBytes = 64u << 20);
}
