#include "Sky.hpp"
#include <cstdio>

int main() {
    using namespace StarRun;
    Flight flight;
    if (!flight.start()) return 1;
    flight.touch(15, 60, 0, 10);
    flight.touch(15, 60, 10, 0);
    if (flight.steering) return 8;
    constexpr int stride = width + 13;
    static std::array<Color, stride * height> pixels{};
    Sky sky{pixels.data(), stride};
    sky.draw(flight);
    const auto first = flight.star();
    const auto at = [&](Point p) { return pixels[p.y * stride + p.x]; };
    if (at(first) != rgb(0xfff9e6)) return 2;
    for (unsigned i = 0; i < targets.size() + 1; ++i) {
        const auto point = flight.star();
        flight.touch(point.x * 3, point.y * 3, width * 3, height * 3);
        for (int frame = 0; frame < 110; ++frame)
            if (!flight.tick()) return 3;
        if (flight.score != i + 1 || flight.ship.x != point.x || flight.ship.y != point.y) return 4;
        sky.draw(flight);
        if (at(flight.star()) != rgb(0xfff9e6)) return 5;
    }
    flight.steer(-500, 900);
    for (int i = 0; i < 150; ++i)
        if (!flight.tick()) return 6;
    sky.draw(flight);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < stride; ++x)
            if ((pixels[y * stride + x] != 0) != (x < width)) return 7;
    std::printf("%u frames, %u stars, buffer stride %d\n", flight.frames, flight.score, stride);
}
