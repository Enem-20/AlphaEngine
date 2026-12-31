#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace StarRun {
struct Point { int x, y; };
inline constexpr int width = 400, height = 225;
inline constexpr std::array targets{
    Point{302, 122}, Point{118, 68}, Point{161, 162}, Point{253, 84},
    Point{67, 148}, Point{329, 163}, Point{216, 56}, Point{84, 83}
};

struct Flight {
    std::optional<Alpha::Engine::Runtime> runtime;
    Point ship{88, 116}, destination{ship};
    std::array<Point, 12> trail{};
    unsigned frames{}, score{};
    bool steering{};

    Alpha::Engine::Status start() {
        auto world = Alpha::Engine::Runtime::create({.workers = 1, .headless = true});
        if (!world) return Alpha::Engine::fail(world.error());
        runtime.emplace(std::move(*world));
        auto actor = runtime->createObject("Pilot");
        if (!actor) return Alpha::Engine::fail(actor.error());
        (*actor)->transform().position = {float(ship.x), float(ship.y), 0};
        trail.fill(ship);
        return {};
    }

    Point star() const { return targets[score % targets.size()]; }
    void steer(int x, int y) {
        steering = true;
        destination = {std::clamp(x, 13, width - 14), std::clamp(y, 34, height - 14)};
    }
    void touch(float x, float y, int screenWidth, int screenHeight) {
        if (screenWidth <= 0 || screenHeight <= 0 || !std::isfinite(x) || !std::isfinite(y)) return;
        steer(int(std::clamp(x / screenWidth, 0.f, 1.f) * width + .5f),
              int(std::clamp(y / screenHeight, 0.f, 1.f) * height + .5f));
    }
    Alpha::Engine::Status tick() {
        return runtime->tick(1.f / 60, true, [&] {
            using Alpha::Engine::Transform;
            runtime->each<Transform>([&](Transform& pose) {
                auto& p = pose.position;
                const float dx = destination.x - p.x, dy = destination.y - p.y;
                const float scale = 3.6f / std::max(3.6f, std::sqrt(dx * dx + dy * dy));
                p.x += dx * scale;
                p.y += dy * scale;
                trail[frames++ % trail.size()] = ship;
                ship = {int(p.x + .5f), int(p.y + .5f)};
                const int x = ship.x - star().x, y = ship.y - star().y;
                if (x * x + y * y <= 144) ++score;
            });
        });
    }
};
}
