#pragma once

#include <Alpha/Engine/FixedScript.hpp>

namespace game {
struct OrbitMotion {
    inline static int awake{}, enable{}, start{}, disable{}, destroy{};
    unsigned state{};

    void Awake() { ++awake; }
    void OnEnable() { ++enable; }
    void Start() { ++start; }
    void OnDisable() { ++disable; }
    void OnDestroy() { ++destroy; }
    void Update(Alpha::Engine::FixedScriptContext& self, float dt) {
        if (self.argument() == "fast") self.transform().position.x += dt * 3;
        else self.transform().position.x += dt;
        ++state;
    }
};

struct Unrelated {};
}
