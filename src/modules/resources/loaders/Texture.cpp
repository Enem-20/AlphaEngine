#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>
#include "ImageSource.hpp"
#include <cstring>
#include <new>
#include <span>

namespace {
using namespace Alpha::Engine;

struct OwnedTexture {
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded{nullptr, stbi_image_free};
    ResourceBlock storage;
    Texture asset;
};

template<Format format>
Result<std::unique_ptr<OwnedTexture>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    auto source = imageSource({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, format);
    if (!source) return fail(source.error());
    const auto length = source->length;
    auto image = std::unique_ptr<OwnedTexture>(new (std::nothrow) OwnedTexture{});
    if (!image) return context.transient("Cannot allocate texture");
    image->asset.width = source->width;
    image->asset.height = source->height;
    if (context.memory && !context.memory->isDefault()) {
        auto storage = context.memory->allocate(length, alignof(stbi_uc));
        if (!storage) return context.transient(std::move(storage).error());
        image->storage = std::move(*storage);
    }
    image->decoded = source->decode();
    if (!image->decoded) return fail("Cannot decode texture pixels");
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
