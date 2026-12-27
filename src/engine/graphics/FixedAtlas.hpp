#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <cstring>

namespace Alpha::Engine {
namespace detail {
template<unsigned Pages>
struct LinearAtlas {
    static constexpr unsigned side = 256;
    static constexpr unsigned bytes = side * side * sizeof(std::uint16_t);
#if ALPHA_PS1
    struct SharedPixels {
        std::uint16_t* data{};
        unsigned users{};
        unsigned revision{};
    };
    inline static SharedPixels shared_[Pages]{};
    inline static unsigned revision_{};

    struct Page {
        unsigned revision{};
        SharedPixels* shared{};
        std::uint16_t* pixels{};

        Page() = default;
        Page(const Page&) = delete;
        Page& operator=(const Page&) = delete;
        ~Page() {
            if (shared && --shared->users) return;
            if (shared) shared->data = nullptr;
            detail::resourceArena().release(pixels);
        }

        bool matches(TexturePage image, unsigned offset) const {
            alignas(4) std::uint16_t row[side];
            for (unsigned y = 0; y < image.height; ++y) {
                image.copyRow(y, row);
                if (std::memcmp(pixels + offset + y * side, row, image.width * sizeof(*row))) return false;
            }
            return true;
        }

        Status write(unsigned index, TexturePage image, unsigned offset) {
            if (!pixels) {
                auto& slot = shared_[index];
                if (!slot.users) {
                    slot.data = static_cast<std::uint16_t*>(detail::resourceArena().allocate(bytes));
                    if (!slot.data) return fail("Insufficient texture atlas memory");
                    std::memset(slot.data, 0, bytes);
                }
                shared = &slot;
                pixels = slot.data;
                ++shared->users;
            }
            if (shared && shared->users > 1) {
                if (matches(image, offset)) { revision = shared->revision; return {}; }
                auto* copy = static_cast<std::uint16_t*>(detail::resourceArena().allocate(bytes));
                if (!copy) return fail("Insufficient texture atlas memory");
                std::memcpy(copy, pixels, bytes);
                --shared->users;
                shared = nullptr;
                pixels = copy;
            }
            for (unsigned y = 0; y < image.height; ++y) image.copyRow(y, pixels + offset + y * side);
            revision = ++revision_;
            if (shared) shared->revision = revision;
            return {};
        }
    };
#else
    struct Page {
        alignas(4) std::uint16_t pixels[side * side]{};
        unsigned revision{};
        Status write(unsigned, TexturePage image, unsigned offset) {
            for (unsigned y = 0; y < image.height; ++y) image.copyRow(y, pixels + offset + y * side);
            ++revision;
            return {};
        }
    };
#endif
    static TexturePage texture(const Page& page) noexcept {
        return {page.pixels, side, side, page.revision};
    }
};
}

struct AtlasRegion {
    unsigned page{};
    Sprite area{};
};

template<unsigned Pages, class Storage = detail::LinearAtlas<Pages>>
class FixedAtlas {
    static constexpr unsigned side = Storage::side;
    struct Slot {
        unsigned short heights[side]{};
        typename Storage::Page image;
    };
    Slot pages_[Pages];
    unsigned used_{};

public:
    using Region = AtlasRegion;

    template<class Image = TexturePage, class... Options>
    [[nodiscard]] Result<Region> insert(const Image& image, Options... options) {
        if constexpr (requires { image.valid(); })
            if (!image.valid()) return fail("Invalid atlas image");
        if (!image.width || !image.height || image.width > side || image.height > side)
            return fail("Invalid atlas dimensions");
        for (unsigned p = 0; p < Pages; ++p) {
            auto& page = pages_[p];
            unsigned left{}, top = side + 1;
            for (unsigned x = 0; x + image.width <= side; ++x) {
                unsigned y{};
                for (unsigned i = x; i < x + image.width; ++i) {
                    if (page.heights[i] > y) y = page.heights[i];
                    if (y >= top) break;
                }
                if (y < top) {
                    top = y;
                    left = x;
                    if (!top) break;
                }
            }
            if (top + image.height > side) continue;
            auto written = page.image.write(p, image, top * side + left, options...);
            if (!written) return fail(written.error());
            for (unsigned i = left; i < left + image.width; ++i) page.heights[i] = top + image.height;
            if (p == used_) ++used_;
            return Region{p, {static_cast<unsigned char>(left), static_cast<unsigned char>(top),
                              static_cast<unsigned short>(image.width), static_cast<unsigned short>(image.height)}};
        }
        return fail("Texture atlas is full");
    }

    unsigned size() const noexcept { return used_; }
    TexturePage page(unsigned i) const noexcept {
        if (i >= used_) return {};
        return Storage::texture(pages_[i].image);
    }
};
}
