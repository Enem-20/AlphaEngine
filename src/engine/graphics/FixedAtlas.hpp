#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <cstring>

namespace Alpha::Engine {
template<unsigned Pages>
class FixedAtlas {
    static constexpr unsigned side = 256;
    struct Page {
        alignas(4) std::uint16_t pixels[side * side]{};
        unsigned short heights[side]{};
        unsigned revision{};
    };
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
            for (unsigned y = 0; y < image.height; ++y) {
                auto* row = page.pixels + (top + y) * side + left;
                if (image.pixels)
                    std::memcpy(row, image.pixels + y * image.width, image.width * sizeof(*row));
                else
                    for (unsigned x = 0; x < image.width; ++x)
                        row[x] = TexturePage::pack(image.rgba + 4 * (y * image.width + x));
            }
            for (unsigned i = left; i < left + image.width; ++i) page.heights[i] = top + image.height;
            if (p == used_) ++used_;
            ++page.revision;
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
