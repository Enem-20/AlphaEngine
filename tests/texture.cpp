#include "Check.hpp"
#include "../src/tools/import/TextureBake.hpp"
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/AssetStream.hpp>
#include <thread>

#include <algorithm>
#include <array>

using namespace Alpha::Engine;

namespace {
static_assert([] {
    unsigned count{};
    detail::visitFields<Texture>([&]<auto>(std::string_view name) {
        if (name == "mips") count += 4;
        ++count;
    });
    return count == 3;
}());

constexpr std::uint8_t png[]{
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x06, 0x00, 0x00, 0x00, 0xf4, 0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00,
    0x11, 0x49, 0x44, 0x41, 0x54, 0x08, 0xd7, 0x63, 0xf8, 0xcf, 0xc0, 0xd0,
    0xc0, 0xf0, 0x9f, 0xe1, 0x3f, 0x00, 0x0e, 0x7d, 0x03, 0x7e, 0xfa, 0xe7,
    0x80, 0xf4, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
    0x60, 0x82
};

constexpr std::uint8_t jpeg[]{
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43,
    0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08, 0x07, 0x07, 0x07, 0x09,
    0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d, 0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12,
    0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f, 0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20,
    0x24, 0x2e, 0x27, 0x20, 0x22, 0x2c, 0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29,
    0x2c, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1f, 0x27, 0x39, 0x3d, 0x38, 0x32,
    0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x01,
    0x00, 0x01, 0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00, 0x14, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xc4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00,
    0x3f, 0xff, 0xd9
};

constexpr std::uint8_t bmp[]{
    'B','M', 62,0,0,0, 0,0,0,0, 54,0,0,0,
    40,0,0,0, 1,0,0,0, 2,0,0,0, 1,0, 24,0,
    0,0,0,0, 8,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,
    255,0,0,0, 0,0,255,0
};
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    const std::filesystem::path root = "texture-data";
    auto write = [&](const char* name, std::span<const std::uint8_t> bytes) {
        MUST(writeDocumentFile(root / name, {reinterpret_cast<const char*>(bytes.data()), bytes.size()}));
    };
    write("color.png", png);
    write("other.PnG", png);
    write("gray.jpg", jpeg);
    write("gray.jpeg", jpeg);
    write("rows.bmp", bmp);
    auto topDown = std::to_array(bmp);
    topDown[22] = 0xfe;
    topDown[23] = topDown[24] = topDown[25] = 0xff;
    write("top.bmp", topDown);

    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    auto load = [&](const char* path) { return runtime.resources().load<Texture>(path); };
    CHECK_ERROR(load("color.png"));
    MUST(runtime.loadModule(argv[2]));
    constexpr WorldAsset files[]{{"color.png", WorldAssetKind::Texture, 8}};
    AssetStream<Runtime, 1> stream;
    CHECK_ERROR(stream.open(runtime, files, 8, 7));
    MUST(stream.open(runtime, files, 8, 8));
    for (unsigned i = 0; i < 10000 && stream.status("color.png") != AssetState::Ready; ++i) {
        stream.request("color.png");
        stream.update();
        std::this_thread::yield();
    }
    CHECK(stream.status("color.png") == AssetState::Ready);
    CHECK(stream.usage().peakRam == 8 && stream.usage().peakVram == 8 && stream.usage().loads == 1);
    const auto color = MUST(load("color.png"));
    const TextureRef ref{"color.png"};
    const TextureHandle retained = color.handle();
    CHECK(retained && MUST(ref.load(runtime.resources())).handle() == retained);
    stream.update(); // drop demand, the previous frame keeps its snapshot
    CHECK(!stream.usage().ram && !stream.usage().vram && stream.usage().releases == 1);
    stream.close();
    CHECK(color.handle() == retained);
    CHECK(MUST(load("other.PnG"))->width == 2);
    constexpr std::uint8_t rgba[]{255, 0, 0, 128, 0, 255, 0, 255};
    CHECK(color->width == 2 && color->height == 1 && std::ranges::equal(color->pixels, rgba));
    CHECK(!color->mips);
    {
        using namespace texture_levels;
        static_assert(levels(7, 1) == 3 && extent(7, 1) == 3 && extent(1, 2) == 1);
        static_assert(offset(TextureEncoding::Bc1, 7, 1, 3) == 32);
        constexpr std::uint8_t odd[]{255,0,0,255, 0,255,0,0, 0,0,255,255};
        constexpr std::uint8_t averaged[]{128,0,128,170};
        auto encoded = bake::texture(odd, 3, 1, TextureEncoding::Rgba8);
        auto save = [&](const char* name, const std::string& data) {
            write(name, {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()});
        };
        save("odd.atex", encoded);
        const auto raw = MUST(load("odd.atex"));
        CHECK(raw->mips && raw->mips->levels == 2 && raw->mips->bytes.size() == 16);
        CHECK(raw->pixels.data() == raw->mips->bytes.data() && std::ranges::equal(raw->pixels, odd));
        CHECK(std::ranges::equal(raw->mips->bytes.last(4), averaged));
        CHECK(bake::texture(odd, 3, 1, TextureEncoding::Etc2) == encoded);
        save("alpha.atex", bake::texture(rgba, 2, 1, TextureEncoding::Bc1));
        const auto alpha = MUST(load("alpha.atex"));
        CHECK(alpha->mips->encoding == TextureEncoding::Bc3 && std::ranges::equal(alpha->pixels, rgba));
        for (auto mode : {TextureEncoding::Bc1, TextureEncoding::Etc2}) {
            const auto* name = mode == TextureEncoding::Bc1 ? "bc.atex" : "etc.atex";
            const std::vector<std::uint8_t> opaque(7 * 11 * 4, 255);
            auto packed = bake::texture(opaque, 7, 11, mode);
            CHECK(packed == bake::texture(opaque, 7, 11, mode) && packed.size() < opaque.size());
            save(name, packed);
            const auto image = MUST(load(name));
            CHECK(image->mips->encoding == mode && image->mips->levels == 4);
            CHECK(std::ranges::equal(image->pixels, opaque));
        }
        CHECK(bake::texture(odd, 2, 1, TextureEncoding::Bc1).empty());
        save("short.atex", encoded.substr(0,encoded.size()-1));
        encoded.back() ^= 1;
        save("checksum.atex", encoded);
        encoded.back() ^= 1;
        encoded[9] = 1;
        save("levels.atex", encoded);
        for (auto path : {"short.atex", "checksum.atex", "levels.atex"}) CHECK_ERROR(load(path));
    }
    MUST(runtime.jobs().parallelFor(32, [&](std::size_t i) {
        auto gray = MUST(load(i % 2 ? "gray.jpg" : "gray.jpeg"));
        constexpr std::uint8_t pixel[]{128, 128, 128, 255};
        CHECK(gray->width == 1 && gray->height == 1 && std::ranges::equal(gray->pixels, pixel));
        auto rows = MUST(load(i % 2 ? "rows.bmp" : "top.bmp"));
        constexpr std::uint8_t redBlue[]{255, 0, 0, 255, 0, 0, 255, 255};
        constexpr std::uint8_t blueRed[]{0, 0, 255, 255, 255, 0, 0, 255};
        CHECK(rows->width == 1 && rows->height == 2);
        CHECK(std::ranges::equal(rows->pixels, i % 2 ? redBlue : blueRed));
    }));

    write("wrong.jpg", png);
    write("wrong.png", bmp);
    write("wrong.bmp", jpeg);
    write("unknown.txt", png);
    write("short.bmp", std::span(bmp).first(58));
    write("short.jpg", std::span(jpeg).first(152));
    write("short.png", std::span(png).first(48));
    auto huge = std::to_array(png);
    huge[16] = 1;
    write("huge.png", huge);
    huge[16] = 0;
    huge[18] = huge[22] = 0x30;
    write("large.png", huge);
    for (auto path : {"wrong.jpg", "wrong.png", "wrong.bmp", "unknown.txt", "short.bmp",
                      "short.jpg", "short.png", "huge.png", "large.png"})
        CHECK_ERROR(load(path));

    MUST(runtime.loadModule(argv[2]));
    const auto next = MUST(load("color.png"));
    MUST(runtime.unloadModule("AlphaTexture"));
    CHECK_ERROR(load("color.png"));
    CHECK(std::ranges::equal(color->pixels, rgba) && std::ranges::equal(next->pixels, rgba));
}
