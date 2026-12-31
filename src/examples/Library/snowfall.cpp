// An ordinary C++ host. No window, game loop, scripts or asset compiler.
#include <Alpha/Engine/Archetype.hpp>
#include <Alpha/Engine/Jobs.hpp>
#include <cstdio>

namespace {
using namespace Alpha::Engine;
constexpr int width = 72, height = 24, frames = 96;
constexpr unsigned flakes = 4096;
struct Point { int x, y; };
struct Fall { int speed; };

Point initial(unsigned slot) {
    const unsigned seed = 1664525u * slot + 1013904223u;
    return {int((seed >> 16) % width), -int(seed % 2048)};
}
Fall velocity(unsigned slot) { return {1 + int(slot % 3)}; }

int roof(int x) {
    const int house = x / 18;
    const int offset = x % 18 - 9;
    if (offset < -7 || offset > 7) return height - 1;
    return 9 + (house * 5) % 8 + (offset < 0 ? -offset : offset);
}

struct Snow {
    Archetype<flakes, Point, Fall> falling;
    Archetype<flakes, Point> settled;

    Status step(Jobs& jobs) {
        auto status = falling.parallelEach<Point, Fall>(jobs,
            [](Point& p, const Fall& v) { p.y += v.speed; }, 512);
        if (!status) return status;

        // All workers have finished. Traverse backwards so the row swapped
        // in from the tail has already been checked for contact.
        for (auto row = falling.size(); row-- > 0;) {
            auto& p = falling.column<Point>()[row];
            const int surface = roof(p.x);
            if (p.y < surface) continue;
            p.y = surface;
            if (!falling.moveTo(falling.slots()[row], settled)) return fail("Duplicate snowflake");
        }
        return {};
    }

    bool valid() const {
        if (!falling.size() || !settled.size() || falling.size() + settled.size() != flakes) return false;
        for (unsigned i = 0; i < flakes; ++i) {
            auto expected = initial(i);
            expected.y += frames * velocity(i).speed;
            const int surface = roof(expected.x);
            const bool landed = expected.y >= surface;
            const auto* point = landed ? settled.get<Point>(i) : falling.get<Point>(i);
            if (!point || point->x != expected.x || point->y != (landed ? surface : expected.y)) return false;
        }
        return true;
    }

    void print() const {
        char sky[height][width + 1]{};
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                sky[y][x] = y <= roof(x) ? ' ' : (x % 4 == 1 && y % 3 == 2) ? '+' : '#';
        falling.each<Point>([&](const Point& p) { if (p.y >= 0) sky[p.y][p.x] = '.'; });
        settled.each<Point>([&](const Point& p) { sky[p.y][p.x] = '*'; });
        for (const auto& line : sky) std::puts(line);
        std::printf("Falling %u, landed %u\n", falling.size(), settled.size());
    }
};

Status run() {
    auto jobs = Jobs::create(2);
    if (!jobs) return fail(jobs.error());
    Snow snow;
    for (unsigned i = 0; i < flakes; ++i)
        if (!snow.falling.insert(i, initial(i), velocity(i))) return fail("Invalid slot");
    for (int i = 0; i < frames; ++i)
        if (auto result = snow.step(*jobs); !result) return result;
    if (!snow.valid()) return fail("Snowfall differs from the analytic solution");
    snow.print();
    return {};
}
}

int main() {
    if (auto status = run(); !status) {
        std::fprintf(stderr, "Snowfall: %s\n", status.error().c_str());
        return 1;
    }
}
