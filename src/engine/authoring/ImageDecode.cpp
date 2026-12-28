#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include "ImageSource.hpp"

namespace Alpha::Engine::Authoring {
Result<DecodedImage> decodeImage(std::string_view bytes, std::size_t limit) {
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
