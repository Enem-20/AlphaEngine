#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>
#include <concepts>
#include <span>
#include <cstddef>
#include <numbers>

namespace Alpha::Engine {
struct CurveKey {
    float time, value, inSlope, outSlope;
};

struct SpriteKey {
    float time;
    unsigned frame;
};

inline float sampleCurve(std::span<const CurveKey> keys, float time) {
    if (keys.empty())
        return 0;
    if (time <= keys.front().time)
        return keys.front().value;
    for (size_t i = 1; i < keys.size(); ++i) {
        const auto& b = keys[i];
        if (time >= b.time)
            continue;
        const auto& a = keys[i - 1];
        float dt = b.time - a.time;
        if (dt <= 0 || !std::isfinite(a.outSlope) || !std::isfinite(b.inSlope))
            return a.value;
        float u = (time - a.time) / dt;
        return std::lerp(a.value, b.value, u * u * (3 - 2 * u)) +
               dt * u * (1 - u) * ((1 - u) * a.outSlope - u * b.inSlope);
    }
    return keys.back().value;
}

inline unsigned spriteFrame(std::span<const SpriteKey> keys, float time, float duration) {
    if (keys.empty() || duration <= 0)
        return 0;
    float t = std::fmod(std::max(0.f, time), duration);
    unsigned frame = keys.front().frame;
    for (auto& key : keys) {
        if (key.time > t)
            break;
        frame = key.frame;
    }
    return frame;
}

struct PathFollower2D {
    Point2D position{};
    float angle{};
    size_t next{};

    void start(std::span<const Point2D> path) {
        if (path.empty())
            return;
        position = path.front();
        next = path.size() > 1 ? 1 : 0;
    }

    void update(std::span<const Point2D> path, float speed, float dt, float turnSpeed = 0) {
        if (path.size() < 2 || dt <= 0)
            return;
        if (next >= path.size())
            start(path);
        const Point2D delta = path[next] - position;
        const auto step = delta.limit(std::max(0.f, speed) * dt);
        position = position + step;
        if (turnSpeed > 0 && step.dot(step) > .000001f) {
            float target = std::atan2(step.y, step.x) * 180.f / std::numbers::pi_v<float>;
            angle += std::clamp(std::remainder(target - angle, 360.f), -turnSpeed * dt, turnSpeed * dt);
        }
        if ((path[next] - position).length() < .01f)
            next = (next + 1) % path.size();
    }
};

template <class Vector> struct SecondOrderMotion {
    Vector previous{}, position{}, velocity{};
    float frequency{1}, damping{1}, response{};

    Vector advance(float dt, Vector target, Vector speed) {
        if (!(dt > 0 && frequency > 0))
            return position;
        float w = 2 * std::numbers::pi_v<float> * frequency;
        float k1 = 2 * damping / w;
        float k2 = std::max(1 / (w * w), 1.1f * (dt * dt / 4 + dt * k1 / 2));
        position = position + velocity * dt;
        velocity =
            velocity + (target + speed * (response * damping / w) - position - velocity * k1) * (dt / k2);
        previous = target;
        return position;
    }
    Vector advance(float dt, Vector target) {
        if (!(dt > 0))
            return position;
        return advance(dt, target, (target - previous) * (1 / dt));
    }
};
}
