#pragma once

#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/Asset.hpp>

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

    static bool read(GameAssets::Stream& source, void* data, unsigned size) {
        auto received = source.read(data, size);
        return received && *received == size;
    }

    static bool readPixels(GameAssets::Stream& source, Channel* dst, unsigned count, bool legacy) {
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

    bool indexed(GameAssets::Stream& source, unsigned count, unsigned entries) {
        Channel palette[256 * channels];
        if (!readPixels(source, palette, entries, false)) return false;
        unsigned char indices[256];
        for (unsigned first = 0; first < count;) {
            const unsigned n = count - first > 256 ? 256 : count - first;
            if (!read(source, indices, n)) return false;
            for (unsigned i = 0; i < n; ++i) {
                if (indices[i] >= entries) return false;
                for (unsigned c = 0; c < channels; ++c)
                    pixels_[(first + i) * channels + c] = palette[indices[i] * channels + c];
            }
            first += n;
        }
        return true;
    }

    [[nodiscard]] Status decode(GameAssets::Stream& stream, unsigned pixels, unsigned colors,
                                Asset<Texture>& image, Asset<Material>& description) {
        const auto size = stream.size();
        unsigned char header[20];
        if (!read(stream, header, sizeof(header)) || header[0] != 'A' || header[1] != 'M' ||
            header[2] != 'T' || (header[3] != '1' && header[3] != '2')) return fail("Invalid material header");
        const unsigned w = word(header+4), h = word(header+6), n = dword(header+16);
        const auto revision = dword(header+8);
        if (!w || !h || w > 256 || h > 256 || w*h > pixels || !revision || n > colors ||
            n > (size - sizeof(header)) / 4) return fail("Material dimensions or storage mismatch");
        image = {};
        description = {};
        width_ = height_ = revision_ = tint_ = count_ = 0;
        if (n && !read(stream, colors_, n * 4)) return fail("Cannot read material colors");
        const bool legacy = header[3] == '1';
        unsigned entries = 0;
        if (!legacy) {
            unsigned char length[2];
            if (!read(stream, length, 2) || (entries = word(length)) > 256) return fail("Invalid material palette");
        }
        const unsigned count = w * h;
        const unsigned bytes = entries ? entries * 4 + count : count * (legacy ? 2 : 4);
        if (size - stream.position() != bytes) return fail("Material texture size mismatch");
        if (!(entries ? indexed(stream, count, entries) : readPixels(stream, pixels_, count, legacy)))
            return fail("Invalid material texture");
        width_ = w;
        height_ = h;
        revision_ = revision;
        tint_ = dword(header+12);
        count_ = n;
        return {};
    }
};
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
        detail::MaterialDecoder reader{pixels_, colors_, width_, height_, revision_, tint_, count_};
        return reader.decode(*stream, PixelCapacity, ColorCapacity, image_, description_);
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
