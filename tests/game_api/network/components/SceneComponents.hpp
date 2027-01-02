#pragma once

#include <defaults/PlayerInput.hpp>
#include <defaults/SceneExit.hpp>
#include <defaults/Spin.hpp>
#include <defaults/Velocity.hpp>
#include <Alpha/Engine/ComponentRef.hpp>
#if ALPHA_EDITOR
#include <Alpha/Contracts/Transform.hpp>
#endif

namespace Gameplay::Components {
struct Health {
    int hp{100}, local{};
    Alpha::Engine::ObjectRef target{};
    Alpha::Engine::ComponentRef<Health> ally{};
#if !ALPHA_HAS_STATIC_REFLECTION
    static constexpr void editorFields(auto& value, auto visit) {
        visit("hp", value.hp);
        visit("local", value.local);
        visit("target", value.target);
        visit("ally", value.ally);
    }
#endif
};
#if ALPHA_EDITOR
struct Tracking {
    struct Focus {
        Alpha::Engine::ComponentRef<Health> subject;
    } focus;
    Alpha::Engine::ComponentRef<Alpha::Engine::Transform> follow;
    int number{};
};
#endif
}
