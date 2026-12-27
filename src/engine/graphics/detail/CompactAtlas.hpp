#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/PaletteRow.hpp>
#include <new>

namespace Alpha::Engine::detail {

struct CompactAtlas {
    static constexpr unsigned side = 256;
    using Pixel = std::uint16_t;

    struct Image {
        Image** cache;
        unsigned revision, users;
        unsigned short width, height, entries;
        PaletteRow layout;

        void release() {
            if (--users) return;
            if (cache && *cache == this) *cache = nullptr;
            resourceArena().release(this);
        }

        Pixel* data() noexcept { return reinterpret_cast<Pixel*>(this + 1); }

        void copy(unsigned row, Pixel* out) const noexcept {
            const auto* data = reinterpret_cast<const Pixel*>(this + 1);
            if (!entries) {
                std::memcpy(out, data + row * width, width * sizeof(Pixel));
                return;
            }
            const auto* indices = reinterpret_cast<const std::uint8_t*>(data + entries);
            layout.expand(indices + row * layout.bytes(width), width, data, out);
        }

        Status load(const auto& image) {
            if (!entries) return image.readPixels(data(), width * height);
            if (!image.readPixels(data(), entries)) return fail("Invalid material palette");
            auto* indices = reinterpret_cast<std::uint8_t*>(data() + entries);
            if constexpr (requires { image.packed; }) {
                if (image.packed) {
                    const auto stride = layout.bytes(width);
                    if (!image.readIndices(indices, stride * height)) return fail("Invalid material texture");
                    if (entries > 1 && std::has_single_bit(entries)) return {};
                    for (unsigned y = 0; y < height; ++y)
                        if (!layout.each(indices + y * stride, width, [this](unsigned, unsigned i) { return i < entries; }))
                            return fail("Invalid material index");
                    return {};
                }
            }
            std::uint8_t row[side];
            for (unsigned y = 0; y < height; ++y) {
                if (!image.readIndices(row, width)) return fail("Invalid material texture");
                for (unsigned x = 0; x < width; ++x)
                    if (row[x] >= entries) return fail("Invalid material index");
                layout.pack(row, width, indices);
                indices += layout.bytes(width);
            }
            return {};
        }
    };

    struct Resident {
        Image& image;
        unsigned short width{image.width}, height{image.height};
    };

    struct Block {
        Block* previous;
        Image* image;
        unsigned short x, y;
    };

    struct Page {
        inline static unsigned serial{};
        Block* head{};
        unsigned revision{};
        Page() = default;
        Page(const Page&) = delete;
        Page& operator=(const Page&) = delete;
        ~Page() {
            while (head) {
                auto* block = head;
                head = head->previous;
                block->image->release();
                resourceArena().release(block);
            }
        }

        Status append(unsigned offset, unsigned w, unsigned h, unsigned entries, auto load,
                      Image** cache = nullptr, unsigned version = 0) {
            if (entries > 256) return fail("Invalid material palette");
            Image* image = cache ? *cache : nullptr;
            if (image && image->revision == version && image->width == w && image->height == h &&
                image->entries == entries) {
                ++image->users;
            } else {
                const PaletteRow layout(entries);
                const auto stride = entries ? layout.bytes(w) : w * sizeof(Pixel);
                auto* memory = resourceArena().allocate(sizeof(Image) + entries * sizeof(Pixel) + h * stride);
                if (!memory) return fail("Insufficient texture atlas memory");
                image = new (memory) Image{cache, version, 1, static_cast<unsigned short>(w),
                                           static_cast<unsigned short>(h), static_cast<unsigned short>(entries), layout};
                if (auto result = load(*image); !result) {
                    image->release();
                    return result;
                }
            }
            return place(offset, image, cache);
        }

        Status place(unsigned offset, Image* image, Image** cache) {
            auto* memory = resourceArena().allocate(sizeof(Block));
            if (!memory) {
                image->release();
                return fail("Insufficient texture atlas memory");
            }
            head = new (memory) Block{head, image, static_cast<unsigned short>(offset % side),
                                      static_cast<unsigned short>(offset / side)};
            if (cache) *cache = image;
            revision = ++serial;
            return {};
        }

        Status write(unsigned, const Resident& resident, unsigned offset) {
            ++resident.image.users;
            return place(offset, &resident.image, nullptr);
        }

        Status write(unsigned, TexturePage image, unsigned offset) {
            return append(offset, image.width, image.height, 0, [&](Image& storage) -> Status {
                for (unsigned y = 0; y < image.height; ++y) image.copyRow(y, storage.data() + y * image.width);
                return {};
            });
        }

        Status write(unsigned, const auto& image, unsigned offset, Image** cache = nullptr) {
            return append(offset, image.width, image.height, image.entries,
                          [&](Image& storage) { return storage.load(image); }, cache, image.revision);
        }
    };

    static void readRow(const void* source, unsigned row, Pixel* out) noexcept {
        std::memset(out, 0, side * sizeof(Pixel));
        for (auto* block = static_cast<const Block*>(source); block; block = block->previous)
            if (row - block->y < block->image->height) block->image->copy(row - block->y, out + block->x);
    }

    static TexturePage texture(const Page& page) noexcept {
        return {nullptr, side, side, page.revision, nullptr, nullptr, page.head, readRow};
    }
};
}
