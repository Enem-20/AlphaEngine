#pragma once

#include <Alpha/Engine/Script.hpp>

namespace game::stats {

inline constexpr float walkingSpeed = GAME_SPEED == 2 ? 3.0f : 1.0f;

struct StepState {
    static constexpr auto type = "Test.StepState.v1";
    int steps{};
    int starts{};
};

struct StepCounter {
    StepState state;
    void Start() { ++state.starts; }
    void Update(const Alpha::Engine::ScriptContext& ctx, float) {
        state.steps += GAME_SPEED == 2 ? 10 : 1;
        ctx.transform().position.y = static_cast<float>(state.steps);
        ctx.transform().position.z = static_cast<float>(state.starts);
    }
};

}
