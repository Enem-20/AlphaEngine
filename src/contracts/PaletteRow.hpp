#pragma once

#include <bit>
#include <cstdint>
#include <cstring>

namespace Alpha::Engine::detail {
class PaletteRow {
    unsigned char bits_;

public:
    explicit constexpr PaletteRow(unsigned entries) noexcept
        : bits_(entries > 1 ? std::bit_width(entries - 1) : 1) {}

    constexpr unsigned bytes(unsigned width) const noexcept { return (width * bits_ + 7) / 8; }

    void pack(const std::uint8_t* indices, unsigned width, std::uint8_t* out) const noexcept {
        if (bits_ == 8) {
            std::memcpy(out, indices, width);
            return;
        }
        unsigned pending = 0, count = 0;
        for (unsigned i = 0; i < width; ++i) {
            pending |= unsigned(indices[i]) << count;
            count += bits_;
            if (count >= 8) {
                *out++ = static_cast<std::uint8_t>(pending);
                pending >>= 8;
                count -= 8;
            }
        }
        if (count) *out = static_cast<std::uint8_t>(pending);
    }

    bool each(const std::uint8_t* in, unsigned width, auto visit) const noexcept {
        if (bits_ == 8) {
            for (unsigned i = 0; i < width; ++i)
                if (!visit(i, in[i])) return false;
            return true;
        }
        const unsigned mask = (1u << bits_) - 1;
        unsigned pending = 0, count = 0;
        for (unsigned i = 0; i < width; ++i) {
            if (count < bits_) {
                pending |= unsigned(*in++) << count;
                count += 8;
            }
            if (!visit(i, pending & mask)) return false;
            pending >>= bits_;
            count -= bits_;
        }
        return true;
    }

    void expand(const std::uint8_t* in, unsigned width, const std::uint16_t* palette,
                std::uint16_t* out) const noexcept {
        each(in, width, [&](unsigned i, unsigned index) {
            out[i] = palette[index];
            return true;
        });
    }
};
}
