#pragma once

#include <Alpha/Engine/FontText.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <span>

namespace Alpha::Engine::UI {
class FixedFont {
    static constexpr unsigned side = 12, columns = 21, rows = 10, stride = side * columns;
    struct Glyph {
        unsigned short code;
        unsigned char x, y, advance;
        signed char offset;
    };
    Glyph glyphs_[columns * rows]{};
    unsigned count_{}, revision_{};
    alignas(4) std::uint16_t pixels_[stride * rows * side]{};

    const Glyph& next(std::string_view& text) const {
        std::uint32_t code{};
        if (!bmfont::decode(text, code)) code = '?';
        if (code >= 32 && code < 127 && code - 32 < count_ && glyphs_[code - 32].code == code)
            return glyphs_[code - 32];
        unsigned lo = 0, hi = count_;
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2;
            if (glyphs_[mid].code < code)
                lo = mid + 1;
            else
                hi = mid;
        }
        return glyphs_[lo < count_ && glyphs_[lo].code == code ? lo : 0];
    }

  public:
    bool load(std::span<const unsigned char> data) {
        constexpr unsigned bytes = 4 + 2 * side;
        if (data.empty() || data.size() % bytes || data.size() / bytes > columns * rows) return false;
        count_ = data.size() / bytes;
        for (unsigned i = 0; i < count_; ++i) {
            auto* p = data.data() + i * bytes;
            auto word = [&](unsigned offset) { return p[offset] | (unsigned(p[offset + 1]) << 8); };
            auto& glyph = glyphs_[i];
            glyph.code = word(0);
            if (i && glyph.code <= glyphs_[i - 1].code) return false;
            glyph.x = i % columns * side;
            glyph.y = i / columns * side;
            glyph.advance = p[2];
            glyph.offset = int(p[3]) - 16;
            for (unsigned y = 0; y < side; ++y) {
                unsigned bits = word(4 + 2 * y);
                auto* row = pixels_ + (glyph.y + y) * stride + glyph.x;
                for (unsigned x = 0; x < side; ++x)
                    row[x] = bits & (1u << x) ? 0xffff : 0;
            }
        }
        ++revision_;
        return true;
    }
    TexturePage texture() const { return {pixels_, stride, rows * side, revision_}; }
    int width(std::string_view text) const {
        int result{};
        while (!text.empty())
            result += next(text).advance;
        return result;
    }
    bool print(GameFrame& frame, unsigned short page, int left, int y, int width, int lines,
               std::string_view text, unsigned tint) const {
        int x = left;
        unsigned remaining{};
        while (!text.empty()) {
            if (!remaining) {
                if (text.front() == '\n') {
                    y += side;
                    x = left;
                    --lines;
                    text.remove_prefix(1);
                    continue;
                }
                if (text.front() == ' ') {
                    if (x > left) x += glyphs_[0].advance;
                    text.remove_prefix(1);
                    continue;
                }
                auto end = text.find_first_of(" \n");
                remaining = end == text.npos ? text.size() : end;
                if (x > left && x + this->width(text.substr(0, remaining)) > left + width) {
                    x = left;
                    y += side;
                    --lines;
                }
            }
            auto before = text.size();
            const auto& glyph = next(text);
            remaining -= before - text.size();
            if (x > left && x + glyph.advance > left + width) {
                x = left;
                y += side;
                --lines;
            }
            if (lines <= 0) return false;
            short l = short(x + glyph.offset), t = short(y), r = short(l + side), b = short(t + side);
            if (!frame.submit({{{l, t}, {r, t}, {r, b}, {l, b}}, tint, glyph.x, glyph.y, side, side, {page}}))
                return false;
            x += glyph.advance;
        }
        return true;
    }
};
}
