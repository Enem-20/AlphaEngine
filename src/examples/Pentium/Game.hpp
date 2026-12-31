#pragma once

#include <Alpha/Engine/Archetype.hpp>
#include <Alpha/Engine/TextStream.hpp>

namespace Pentium {
struct Position { int x, y; };
struct Motion { int speed; };

struct Game {
    Alpha::Engine::Archetype<5, Position, Motion> patrol;
    Position player{20, 96};
    unsigned score{};
    constexpr Game() {
        for (unsigned i = 0; i < patrol.capacity; ++i)
            (void)patrol.insert(i, {60 + int(i) * 49, 22 + int(i) * 29}, {i % 2 ? -2 : 2});
    }
};

constexpr void update(Game& game, unsigned keys) {
    if (keys & 16) { game = Game{}; return; }
    auto& p = game.player;
    if ((keys & 1) && p.x > 8) p.x -= 2;
    if ((keys & 2) && p.x < 304) p.x += 2;
    if ((keys & 4) && p.y > 20) p.y -= 2;
    if ((keys & 8) && p.y < 182) p.y += 2;
    game.patrol.each<Position, Motion>([&](Position& pos, Motion& motion) {
        pos.y += motion.speed;
        if (pos.y >= 176 || pos.y <= 22) motion.speed = -motion.speed;
        if (p.x + 8 > pos.x && p.x < pos.x + 10 && p.y + 8 > pos.y && p.y < pos.y + 12)
            p = {20, 96};
    });
    if (p.x >= 296 && p.y >= 78 && p.y <= 112) {
        p = {20, 96};
        ++game.score;
    }
}

constexpr void draw(const Game& game, auto& canvas) {
    canvas.fill(0, 0, 320, 200, 0);
    canvas.fill(4, 16, 312, 178, 1);
    for (int i = 24; i < 300; i += 16) canvas.fill(i, 104, 6, 1, 3);
    canvas.fill(304, 78, 12, 42, 10);
    game.patrol.each<Position>([&](const Position& p) {
        canvas.fill(p.x, p.y, 10, 12, 4);
        canvas.fill(p.x + 1, p.y + 1, 8, 4, 12);
    });
    canvas.fill(game.player.x, game.player.y, 8, 8, 11);
    canvas.fill(game.player.x + 3, game.player.y + 1, 4, 3, 15);
    constexpr unsigned digits[]{0x7b6f, 0x2492, 0x73e7, 0x73cf, 0x5bc9,
                                0x79cf, 0x79ef, 0x7249, 0x7bef, 0x7bcf};
    Alpha::Engine::TextStream<10> text;
    text << game.score;
    int x = 6;
    for (char ch : text.view()) {
        for (int i = 0; i < 15; ++i)
            if (digits[ch - '0'] & (1u << (14 - i)))
                canvas.fill(x + (i % 3) * 2, 3 + (i / 3) * 2, 2, 2, 14);
        x += 8;
    }
}
}
