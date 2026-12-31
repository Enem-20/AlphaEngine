#include <Alpha/Engine/Script.hpp>

using namespace Alpha::Engine;

namespace {
struct Drift {
    void Update(ScriptContext& context, float dt) {
        const float speed = context.argument() == "left" ? -2.0f : 2.0f;
        context.transform().position.x += speed * dt;
    }
};
}

ALPHA_MODULE const Module* alphaModule() noexcept {
    static constexpr Behaviour behaviours[]{script<Drift>("Example.Drift")};
    static const Module module{
        .name = "DriftPlugin",
        .behaviours = behaviours,
        .behaviourCount = std::size(behaviours)
    };
    return &module;
}
