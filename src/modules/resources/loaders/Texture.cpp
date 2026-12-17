#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <string_view>

namespace {
constexpr std::size_t maxBytes = 256u << 20;

thread_local std::size_t bufferLimit;
void* resizeBuffer(void* ptr, std::size_t size) {
    return size <= bufferLimit ? std::realloc(ptr, size) : nullptr;
}
}

#define STBI_MALLOC std::malloc
#define STBI_REALLOC resizeBuffer
#define STBI_FREE std::free
#define STBI_MAX_DIMENSIONS 16384
#define STBI_NO_FAILURE_STRINGS
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace {
using namespace Alpha::Engine;

enum class Format { Png, Jpeg, Bmp };

struct OwnedTexture {
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded{nullptr, stbi_image_free};
    ResourceBlock storage;
    Texture asset;
};

bool completeBitmap(const stbi_uc* data, std::size_t size, std::size_t width, std::size_t height) {
    if (size < 26) return false;
    auto little32 = [&](int i) {
        return data[i] | (data[i + 1] << 8) | (data[i + 2] << 16) | (std::uint32_t(data[i + 3]) << 24);
    };
    const auto offset = little32(10), header = little32(14);
    if (header > size - 14 || offset < 14 + header || offset > size) return false;
    const std::size_t bitsAt = header == 12 ? 24 : 28;
    if (size < bitsAt + 2) return false;
    const int bits = data[bitsAt] | (data[bitsAt + 1] << 8);
    if (bits != 1 && bits != 4 && bits != 8 && bits != 16 && bits != 24 && bits != 32) return false;
    const auto stride = (width * bits + 31) / 32 * 4;
    return stride * height <= size - offset;
}

template<Format format>
Result<std::unique_ptr<OwnedTexture>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    if (bytes.empty() || bytes.size() > maxBytes) return fail("Invalid texture file size");
    const std::string_view raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if constexpr (format == Format::Png) {
        if (!raw.starts_with("\x89PNG\r\n\x1a\n") || !raw.ends_with("IEND\xae\x42\x60\x82"))
            return fail("Invalid or incomplete PNG");
    } else if constexpr (format == Format::Jpeg) {
        if (!raw.starts_with("\xff\xd8\xff") || raw.rfind("\xff\xd9") == raw.npos)
            return fail("Invalid or incomplete JPEG");
    } else if (!raw.starts_with("BM")) {
        return fail("Invalid BMP");
    }

    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int size = static_cast<int>(bytes.size());
    int w, h;
    if (!stbi_info_from_memory(data, size, &w, &h, nullptr)) return fail("Invalid texture header");
    if (format == Format::Bmp && h < 0 && h >= -STBI_MAX_DIMENSIONS) h = -h;
    if (w <= 0 || h <= 0 || w > STBI_MAX_DIMENSIONS || h > STBI_MAX_DIMENSIONS)
        return fail("Invalid texture dimensions");
    const auto length = std::size_t(w) * h * STBI_rgb_alpha;
    if (length > maxBytes) return fail("Texture exceeds the RGBA size limit");
    if (format == Format::Bmp && !completeBitmap(data, bytes.size(), w, h))
        return fail("Invalid or incomplete BMP");

    auto image = std::unique_ptr<OwnedTexture>(new (std::nothrow) OwnedTexture{});
    if (!image) return context.transient("Cannot allocate texture");
    image->asset.width = w;
    image->asset.height = h;
    if (context.memory && !context.memory->isDefault()) {
        auto storage = context.memory->allocate(length, alignof(stbi_uc));
        if (!storage) return context.transient(std::move(storage).error());
        image->storage = std::move(*storage);
    }
    bufferLimit = std::max(bytes.size() * 2, length * 4 + 65536);
    image->decoded.reset(stbi_load_from_memory(data, size, &w, &h, nullptr, STBI_rgb_alpha));
    if (!image->decoded || w != int(image->asset.width) || h != int(image->asset.height))
        return fail("Cannot decode texture pixels");
    if (auto* pixels = image->storage.data()) {
        std::memcpy(pixels, image->decoded.get(), length);
        image->decoded.reset();
        image->asset.pixels = {reinterpret_cast<const stbi_uc*>(pixels), length};
    } else image->asset.pixels = {image->decoded.get(), length};
    return image;
}

constexpr AssetModule assets{assetDecoders(
    assetDecoder<decode<Format::Png>>(".png"),
    assetDecoder<decode<Format::Jpeg>>(".jpg", ".jpeg"),
    assetDecoder<decode<Format::Bmp>>(".bmp"))};
}
