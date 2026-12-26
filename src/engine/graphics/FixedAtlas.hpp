#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <cstring>
#if ALPHA_PS1
#include <stdlib.h>
#endif

namespace Alpha::Engine {
template<unsigned Pages>
class FixedAtlas {
    static constexpr unsigned side = 256;
#if ALPHA_PS1
    struct SharedPixels {
        alignas(4) std::uint16_t data[side * side]{};
        unsigned users{};
        unsigned revision{};
    };
    inline static SharedPixels shared_[Pages]{};
    inline static unsigned revision_{};

    struct Page {
        unsigned short heights[side]{};
        unsigned revision{};
        SharedPixels* shared{};
        std::uint16_t* pixels{};

        Page() = default;
        Page(const Page&) = delete;
        ~Page() {
            if (shared) --shared->users;
            else ::free(pixels);
        }

        bool matches(TexturePage image, unsigned offset) const {
            alignas(4) std::uint16_t row[side];
            for (unsigned y = 0; y < image.height; ++y) {
                image.copyRow(y, row);
                if (std::memcmp(pixels + offset + y * side, row, image.width * sizeof(*row))) return false;
            }
            return true;
        }

        bool write(unsigned index, TexturePage image, unsigned offset) {
            if (!pixels) {
                shared = &shared_[index];
                pixels = shared->data;
                if (!shared->users++) std::memset(pixels, 0, sizeof(shared->data));
            }
            if (shared && shared->users > 1) {
                if (matches(image, offset)) { revision = shared->revision; return true; }
                auto* copy = static_cast<std::uint16_t*>(::malloc(sizeof(shared->data)));
                if (!copy) return false;
                std::memcpy(copy, pixels, sizeof(shared->data));
                --shared->users;
                shared = nullptr;
                pixels = copy;
            }
            for (unsigned y = 0; y < image.height; ++y) image.copyRow(y, pixels + offset + y * side);
            revision = ++revision_;
            if (shared) shared->revision = revision;
            return true;
        }
    };
#else
    struct Page {
        alignas(4) std::uint16_t pixels[side * side]{};
        unsigned short heights[side]{};
        unsigned revision{};
        bool write(unsigned, TexturePage image, unsigned offset) {
            for (unsigned y = 0; y < image.height; ++y) image.copyRow(y, pixels + offset + y * side);
            ++revision;
            return true;
        }
    };
#endif
    Page pages_[Pages];
    unsigned used_{};

public:
    struct Region {
        unsigned page{};
        Sprite area{};
    };

    [[nodiscard]] Result<Region> insert(TexturePage image) {
        if (!image.valid()) return fail("Invalid atlas image");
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
            if (!page.write(p, image, top * side + left)) return fail("Insufficient texture atlas memory");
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
        return {pages_[i].pixels, side, side, pages_[i].revision};
    }
};
}
