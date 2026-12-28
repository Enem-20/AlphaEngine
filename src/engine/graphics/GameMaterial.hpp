#pragma once

#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Contracts/PaletteRow.hpp>

namespace Alpha::Engine {

namespace detail {
struct MaterialDecoder {
#if ALPHA_PS1
    using Channel = std::uint16_t;
    static constexpr unsigned channels = 1;
#else
    using Channel = std::uint8_t;
    static constexpr unsigned channels = 4;
#endif
    Channel* pixels_;
    unsigned* colors_;
    unsigned& width_;
    unsigned& height_;
    unsigned& revision_;
    unsigned& tint_;
    unsigned& count_;

    static unsigned word(const unsigned char* p) { return unsigned(p[0]) | (unsigned(p[1]) << 8); }
    static unsigned dword(const unsigned char* p) { return word(p) | (word(p + 2) << 16); }

    static bool read(auto& source, void* data, unsigned size) {
        auto received = source.read(data, size);
        return received && *received == size;
    }

    static bool readPixels(auto& source, Channel* dst, unsigned count, bool legacy) {
#if ALPHA_PS1
        if (legacy) return read(source, dst, count * 2);
        constexpr unsigned bytes = 4;
#else
        if (!legacy) return read(source, dst, count * 4);
        constexpr unsigned bytes = 2;
#endif
        unsigned char buffer[256];
        while (count) {
            const auto n = count > sizeof(buffer) / bytes ? unsigned(sizeof(buffer) / bytes) : count;
            if (!read(source, buffer, n * bytes)) return false;
            for (unsigned i = 0; i < n; ++i) {
                const auto* p = buffer + i * bytes;
#if ALPHA_PS1
                *dst++ = TexturePage::pack(p);
#else
                TexturePage::expand(word(p), dst);
                dst += channels;
#endif
            }
            count -= n;
        }
        return true;
    }

    struct Layout {
        unsigned width, height, entries, revision, tint, colors;
        bool legacy, packed;
    };

    bool indexed(auto& source, const Layout& info) {
        Channel palette[256 * channels];
        if (!readPixels(source, palette, info.entries, false)) return false;
        unsigned char indices[256];
        const PaletteRow row(info.packed ? info.entries : 256);
        const unsigned count = info.width * info.height;
        const unsigned chunk = info.packed ? info.width : 256;
        for (unsigned first = 0; first < count;) {
            const unsigned n = count - first > chunk ? chunk : count - first;
            if (!read(source, indices, row.bytes(n))) return false;
            if (!row.each(indices, n, [&](unsigned i, unsigned index) {
                if (index >= info.entries) return false;
                for (unsigned c = 0; c < channels; ++c)
                    pixels_[(first + i) * channels + c] = palette[index * channels + c];
                return true;
            })) return false;
            first += n;
        }
        return true;
    }

    [[nodiscard]] static Result<Layout> header(auto& stream, unsigned pixels, unsigned colors) {
        const auto size = stream.size();
        unsigned char header[20];
        if (!read(stream, header, sizeof(header)) || header[0] != 'A' || header[1] != 'M' ||
            header[2] != 'T' || header[3] < '1' || header[3] > '3') return fail("Invalid material header");
        const unsigned w = word(header+4), h = word(header+6), n = dword(header+16);
        const auto revision = dword(header+8);
        if (!w || !h || w > 256 || h > 256 || w*h > pixels || !revision || n > colors ||
            n > (size - sizeof(header)) / 4) return fail("Material dimensions or storage mismatch");
        return Layout{w, h, 0, revision, dword(header + 12), n, header[3] == '1', header[3] == '3'};
    }

    [[nodiscard]] static Status prepare(auto& stream, Layout& info, unsigned* values) {
        if (info.colors && !read(stream, values, info.colors * 4)) return fail("Cannot read material colors");
        if (!info.legacy) {
            unsigned char length[2];
            if (!read(stream, length, 2) || (info.entries = word(length)) > 256) return fail("Invalid material palette");
        }
        if (info.packed && !info.entries) return fail("Invalid material palette");
        const auto stride = info.packed ? PaletteRow(info.entries).bytes(info.width) : info.width;
        const unsigned count = stride * info.height;
        const unsigned bytes = info.entries ? info.entries * 4 + count : count * (info.legacy ? 2 : 4);
        if (stream.size() - stream.position() != bytes) return fail("Material texture size mismatch");
        return {};
    }

    [[nodiscard]] Status decode(auto& stream, unsigned pixels, unsigned colors,
                                Asset<Texture>& image, Asset<Material>& description) {
        auto info = header(stream, pixels, colors);
        if (!info) return fail(info.error());
        image = {};
        description = {};
        width_ = height_ = revision_ = tint_ = count_ = 0;
        if (auto result = prepare(stream, *info, colors_); !result) return result;
        const auto count = info->width * info->height;
        if (!(info->entries ? indexed(stream, *info) : readPixels(stream, pixels_, count, info->legacy)))
            return fail("Invalid material texture");
        width_ = info->width;
        height_ = info->height;
        revision_ = info->revision;
        tint_ = info->tint;
        count_ = info->colors;
        return {};
    }
};

#if ALPHA_PS1
struct MaterialSource {
    GameAssets::Stream& stream;
    unsigned width, height, entries, revision;
    bool legacy, packed;

    static Result<MaterialSource> open(GameAssets::Stream& stream) {
        auto info = MaterialDecoder::header(stream, 256 * 256, 0);
        if (!info) return fail(info.error());
        if (auto result = MaterialDecoder::prepare(stream, *info, nullptr); !result) return fail(result.error());
        return MaterialSource{stream, info->width, info->height, info->entries, info->revision, info->legacy, info->packed};
    }

    Status readPixels(std::uint16_t* out, unsigned count) const {
        if (!MaterialDecoder::readPixels(stream, out, count, legacy)) return fail("Invalid material texture");
        return {};
    }
    bool readIndices(std::uint8_t* out, unsigned count) const {
        return MaterialDecoder::read(stream, out, count);
    }
};
#endif
}

template<unsigned PixelCapacity, unsigned ColorCapacity = 0>
class GameMaterial {
    friend class detail::PackedResources;
    Asset<Texture> image_;
    Asset<Material> description_;
    static_assert(PixelCapacity > 0 && PixelCapacity <= 256 * 256);
    using Channel = detail::MaterialDecoder::Channel;
    static constexpr unsigned channels = detail::MaterialDecoder::channels;
    alignas(4) Channel pixels_[PixelCapacity * channels]{};
    unsigned colors_[ColorCapacity ? ColorCapacity : 1]{};
    unsigned width_{}, height_{}, revision_{}, tint_{}, count_{};

public:
    static constexpr unsigned capacity = PixelCapacity;
    GameMaterial() noexcept = default;

    [[nodiscard]] Status load(GameAssets& assets, const auto& path) {
        auto stream = assets.stream(path);
        if (!stream) return fail(stream.error());
        return decode(*stream);
    }

    [[nodiscard]] Status decode(auto& stream) {
        detail::MaterialDecoder reader{pixels_, colors_, width_, height_, revision_, tint_, count_};
        return reader.decode(stream, PixelCapacity, ColorCapacity, image_, description_);
    }

    TexturePage texture() const noexcept {
#if ALPHA_PS1
        return {pixels_, width_, height_, revision_};
#else
        return {nullptr, width_, height_, revision_, pixels_};
#endif
    }
    unsigned tint() const noexcept { return tint_; }
    [[nodiscard]] Result<unsigned> color(unsigned index) const {
        if (index >= count_) return fail("Unknown material color");
        return colors_[index];
    }
};

}
