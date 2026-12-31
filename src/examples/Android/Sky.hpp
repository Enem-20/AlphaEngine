#pragma once

#include "Flight.hpp"
#include <cstdint>
#include <string_view>

namespace StarRun {
using Color = std::uint32_t;
constexpr Color rgb(Color hex) {
    return 0xff000000u | ((hex & 255u) << 16) | (hex & 0xff00u) | (hex >> 16);
}

// A small RGBA surface shared by the native window and the headless renderer test.
struct Sky {
    Color* data;
    int stride;
    void rect(int x, int y, int w, int h, Color color) const {
        const int left = std::max(0, x), right = std::min(width, x + w);
        if (left >= right) return;
        for (int row = std::max(y, 0); row < std::min(y + h, height); ++row)
            std::fill(data + row * stride + left, data + row * stride + right, color);
    }
    void disk(int x, int y, int r, Color c) const {
        for (int j = -r; j <= r; ++j) {
            const auto half = int(std::sqrt(float(r * r - j * j)));
            rect(x - half, y + j, 2 * half + 1, 1, c);
        }
    }
    void text(int x, int y, std::string_view word, int scale, Color c) const {
        constexpr std::string_view letters = "0123456789ACFHLNORSTUY";
        constexpr unsigned char glyphs[][5]{
            {62,65,65,65,62}, {0,66,127,64,0}, {98,81,73,73,70}, {34,65,73,73,54},
            {24,20,18,127,16}, {39,69,69,69,57}, {62,73,73,73,50}, {1,97,17,9,7},
            {54,73,73,73,54}, {38,73,73,73,62}, {126,9,9,9,126}, {62,65,65,65,34},
            {127,9,9,9,1}, {127,8,8,8,127}, {127,64,64,64,64}, {127,4,8,16,127},
            {62,65,65,65,62}, {127,9,25,41,70}, {38,73,73,73,50}, {1,1,127,1,1},
            {63,64,64,64,63}, {3,4,120,4,3}
        };
        static_assert(letters.size() == std::size(glyphs));
        for (char ch : word) {
            const auto glyph = letters.find(ch);
            if (glyph != letters.npos)
                for (int i = 0; i < 5; ++i)
                    for (int j = 0; j < 7; ++j)
                        if (glyphs[glyph][i] & (1u << j))
                            rect(x + i * scale, y + j * scale, scale, scale, c);
            x += 6 * scale;
        }
    }

    void draw(const Flight& game) const {
        constexpr auto ice = rgb(0xa1edff), gold = rgb(0xffce62), white = rgb(0xfff9e6);
        constexpr auto coral = rgb(0xff706e), navy = rgb(0x161832);
        for (int y = 0; y < height; ++y)
            std::fill_n(data + stride * y, width, rgb(0x0b1030 + (y * 77 / height) * 0x10000
                                                      + (y * 21 / height) * 0x100 + y * 44 / height));
        for (unsigned i = 1; i <= 146; ++i) {
            const int x = (i * 1567u + width - (game.frames / (3 + i % 6)) % width) % width;
            const int y = (i * i * 167u + 131u * i) % (height - 22);
            rect(x, y, 1, 1, i % 5 ? rgb(0x858acc) : ice);
            if (i % 17 == 0) {
                rect(x - 1, y, 3, 1, ice);
                rect(x, y - 1, 1, 3, ice);
            }
        }
        // A ringed planet and the distant ridgeline.
        disk(323, 64, 31, rgb(0x8b7cde));
        disk(327, 68, 29, rgb(0x564eac));
        for (int i = -51; i <= 51; ++i) {
            const int edge = int(std::sqrt(float(51 * 51 - i * i))) / 5;
            rect(323 + i, 64 - i / 4 + edge, 1, 3, rgb(0xd495df));
            if (std::abs(i) > 28) rect(323 + i, 64 - i / 4 - edge, 1, 2, rgb(0x9565b7));
        }
        for (int x = 0; x < width; ++x) {
            const int m = x + int(game.frames / 5 % 2000);
            rect(x, 186 + std::abs(m % 94 - 47) / 2 - std::abs(m % 31 - 15) / 3, 1, 55, rgb(0x412750));
            rect(x, 197 + std::abs((m + 44) % 82 - 41) / 2, 1, 32, navy);
        }
        const auto [x, y] = game.star();
        const int pulse = int(game.frames / 8 % 3);
        disk(x, y, 12 + pulse, rgb(0x75426b));
        for (int i = -10; i <= 10; ++i) {
            const int radius = 34 / (std::abs(i) + 3);
            rect(x - radius, y + i, 2 * radius + 1, 1, gold);
        }
        disk(x, y, 4, white);
        if (game.steering) {
            const auto [tx, ty] = game.destination;
            rect(tx - 3, ty, 7, 1, ice);
            rect(tx, ty - 3, 1, 7, ice);
        }
        const auto [sx, sy] = game.ship;
        for (unsigned i = 0; i < game.trail.size(); ++i) {
            const auto p = game.trail[(game.frames + i) % game.trail.size()];
            disk(p.x - 6, p.y, 1 + i / 5, i < 5 ? rgb(0x8555bf) : coral);
        }
        // A tiny winged courier ship, with an animated thruster.
        rect(sx - 17 + pulse, sy - 1, 11, 3, gold);
        rect(sx - 9, sy - 7, 4, 14, coral);
        rect(sx - 8, sy - 4, 14, 8, white);
        rect(sx + 6, sy - 2, 4, 4, coral);
        rect(sx - 4, sy - 7, 8, 5, rgb(0x359ed3));
        rect(sx, sy - 6, 3, 2, ice);
        rect(sx - 4, sy + 2, 6, 4, coral);
        text(27, 14, "STAR RUN", 2, white);
        text(272, 14, "STARS", 2, gold);
        unsigned points = game.score;
        for (int i = 0; i < 3; ++i, points /= 10) {
            const char digit = char('0' + points % 10);
            text(363 - i * 12, 14, {&digit, 1}, 2, white);
        }
        if (!game.steering) {
            rect(118, 176, 164, 27, navy);
            text(129, 183, "TOUCH TO FLY", 2, ice);
        }
    }
};
}
