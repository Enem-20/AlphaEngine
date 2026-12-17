#pragma once

#include <Alpha/Engine/Script.hpp>

struct Speed {
    unsigned value{};
};

struct Player {
    unsigned state{};

    Alpha::Engine::Status Update(Alpha::Engine::ScriptContext& ctx, float dt) {
        using namespace Alpha::Engine;
        const auto& object = ctx.gameObject();
        const auto* speed = ctx.getComponent<Speed>();
        if (!speed || object.get<Speed>() != speed || object.transform != &ctx.transform() ||
            !object.active || !object.name || !object.id || ctx.argument() != "player")
            return fail("Unexpected script context");
        if (ctx.windows().count() && !ctx.windows().main()) return fail("Missing main window");
        if (ctx.settings().maxFps() != 30) return fail("Unexpected frame limit");
        auto step = ctx.resources().load<unsigned>("player/step.asav");
        if (!step) return fail(step.error());
        ctx.transform().position.x += dt * speed->value * *step;
        state += 1;
        return ctx.shared().set("last", object.name);
    }
};
