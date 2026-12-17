#pragma once

#include <Alpha/Engine/Script.hpp>
#include <Alpha/Engine/GameMath.hpp>

struct Move {
    double state{};

    void Update(Alpha::Engine::ScriptContext& ctx, float dt) {
        state += dt;
        const auto size = float(1.0 + 0.18 * Alpha::Engine::GameMath::sin(2.0 * state));
        auto& transform = ctx.transform();
        transform.scale = {size, size, 1};
        transform.rotation = {0, 0, float(45.0 + 30.0 * Alpha::Engine::GameMath::sin(state))};
    }
};
