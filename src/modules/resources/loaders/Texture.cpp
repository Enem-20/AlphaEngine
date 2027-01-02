#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Contracts/TextureBlocks.hpp>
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

struct StreamedTexture {
    ResourceBlock storage;
    TextureMipData mips;
    Texture asset;
};

Result<std::unique_ptr<StreamedTexture>> decodeLevels(std::span<const std::byte> raw, AssetDecodeContext& context) {
    using namespace texture_levels;
    const std::span data{reinterpret_cast<const std::uint8_t*>(raw.data()), raw.size()};
    const auto layout = validate(data);
    if (!layout) return fail("Invalid ATX1 header or texture payload");
    const auto [w,h,count,rgba,size,encoding] = layout;
    auto image = std::unique_ptr<StreamedTexture>(new (std::nothrow) StreamedTexture{});
    if (!image) return context.transient("Cannot allocate ATX1 texture");
    // CPU renderers and scripts retain access to the base pixels even after
    // the graphics backend has trimmed its own resident chain.
    const auto decoded = layout.storage() - size;
    ResourceMemory fallback;
    auto storage = (context.memory ? *context.memory : fallback).allocate(layout.storage(), alignof(std::uint8_t));
    if (!storage) return context.transient(std::move(storage).error());
    image->storage = std::move(*storage);
    auto* pixels = reinterpret_cast<std::uint8_t*>(image->storage.data());
    std::memcpy(pixels+decoded, data.data()+headerSize, size);
    if (decoded && !decodeLevel(layout,data,0,{pixels,rgba}))
        return fail("Unsupported ATX1 color block");
    image->mips = {encoding, {pixels+decoded,size}, count};
    image->asset = {w,h,{pixels,rgba},&image->mips};
    return image;
}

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
    assetDecoder<decodeLevels>(".atex"),
    assetDecoder<decode<Format::Png>>(".png"),
    assetDecoder<decode<Format::Jpeg>>(".jpg", ".jpeg"),
    assetDecoder<decode<Format::Bmp>>(".bmp"))};
}
