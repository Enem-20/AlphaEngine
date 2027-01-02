#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Contracts/TextureBlocks.hpp>
#include "ImageSource.hpp"

namespace Alpha::Engine::Authoring {
Result<DecodedImage> decodeImage(std::string_view bytes, std::size_t limit) {
    if (bytes.starts_with("ATX1")) {
        const std::span data{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
        const auto layout = texture_levels::validate(data);
        if (!layout || layout.rgba > limit) return fail("Invalid ATX1 image");
        auto rgba = std::shared_ptr<std::uint8_t>(new (std::nothrow) std::uint8_t[layout.rgba],
                                                 std::default_delete<std::uint8_t[]>{});
        if (!rgba || !texture_levels::decodeLevel(layout, data, 0, {rgba.get(),layout.rgba}))
            return fail("Cannot decode ATX1 image");
        return DecodedImage{layout.width,layout.height,std::move(rgba)};
    }
    const auto ext = imageExtension(bytes);
    if (ext.empty()) return fail("Expected a PNG, JPEG or BMP image");
    const auto format = ext == ".png" ? Format::Png : ext == ".bmp" ? Format::Bmp : Format::Jpeg;
    auto source = imageSource(bytes, format, limit);
    if (!source) return fail(source.error());
    auto pixels = source->decode();
    if (!pixels) return fail("Cannot decode texture pixels");
    return DecodedImage{unsigned(source->width), unsigned(source->height), std::move(pixels)};
}
}
