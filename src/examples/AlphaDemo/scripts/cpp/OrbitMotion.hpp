#pragma once

#include "../../Orbit.hpp"
#include <Alpha/Engine/Script.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#include <cmath>
#include <numbers>

namespace motion {
inline float oscillate(float center, float amplitude, float phase) {
    return center + amplitude * std::sin(phase);
}
inline double oscillate(double center, double amplitude, double phase) {
    return center + amplitude * std::sin(phase);
}
}

struct OrbitMotion {
    void Update(Alpha::Engine::ScriptContext& ctx, float dt) {
        auto* orbit = ctx.getComponent<Orbit>();
        if (!orbit) return;
#if ALPHA_PS1
        using namespace Alpha::Engine::FixedMath;
        constexpr int turn = int(2 * std::numbers::pi * (1 << 20) + .5);
        constexpr int phaseScale = int((1 << 24) / (2 * std::numbers::pi) + .5);
        constexpr int rippleScale = int(4096 * 256 * .02 / (2 * std::numbers::pi) + .5);
        const auto delta = (static_cast<long long>(fromFloat<20>(dt)) * fromFloat<16>(orbit->speed)) >> 16;
        auto sum = fromFloat<20>(orbit->angle) + delta;
        if (sum >= turn) sum -= turn;
        else if (sum <= -turn) sum += turn;
        if (sum >= turn || sum <= -turn) sum %= turn;
        const int angle = int(sum);
        orbit->angle = toFloat<20>(angle);
        const int phase = int((static_cast<long long>(angle) * phaseScale + (1ll << 31)) >> 32);
        const int base = fromFloat<8>(orbit->radius);
        const int ripple = phase * 5 + int((static_cast<long long>(base) * rippleScale + 32768) >> 16);
        const auto radius = static_cast<long long>(base) + ((14 * sin12(ripple)) >> 4);
        auto& transform = ctx.transform();
        transform.position.x = toFloat<8>(int(ctx.host().width * 128 + ((radius * cos12(phase)) >> 12)));
        transform.position.y = toFloat<8>(int(ctx.host().height * 128 + ((radius * sin12(phase)) >> 12)));
        transform.rotation.z = toFloat<9>(phase * 45);
#else
        orbit->angle += dt * orbit->speed;
        const float angle = orbit->angle;
        const float radius = motion::oscillate(orbit->radius, 14.f, angle * 5 + orbit->radius * 0.02f);
        ctx.transform().position.x = ctx.host().width * 0.5f + radius * std::cos(angle);
        ctx.transform().position.y = ctx.host().height * 0.5f + radius * std::sin(angle);
        ctx.transform().rotation.z = angle * 180 / std::numbers::pi_v<float>;
#endif
    }
};
