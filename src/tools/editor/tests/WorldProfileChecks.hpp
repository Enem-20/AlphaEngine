#pragma once
#include "WorldPanel.hpp"
namespace Editor {
inline Status checkWorldProfiler() {
    auto runtime = Runtime::create(Config{.workers=1, .headless=true});
    if (!runtime) return fail(runtime.error());
    auto a = runtime->createObject("Fast");
    auto b = runtime->createObject("Slow");
    auto excluded = runtime->createObject("Editor widget");
    if (!a || !b || !excluded || !(*a)->addComponent<Physics::RigidBody2D>())
        return fail("World profiler test setup");
    auto& commands = runtime->draw();
    WorldSamples samples;
    if (FrameCapture::world(commands)) return fail("World sampling enabled outside scope");
    auto simulate = [&]() -> Status {
        auto* trace = FrameCapture::world(commands);
        const auto frame = commands.frame();
        if (!trace || FrameCapture::world(&frame) != trace) return fail("Lost world sampling at presentation");
        trace->resources(trace->context, {.flat=true, .total=1, .resident=1, .side=5});
        trace->region(trace->context, {.id=0, .count=2, .resident=true});
        trace->report({(*a)->id(), 1, 128});
        trace->report({(*b)->id(), 3.5, 32, 2});
        trace->report({(*b)->id(), .5, 8, 0});
        trace->report({(*excluded)->id(), 42, 3});
        return {};
    };
    {
        auto scope = samples.attach(commands);
        if (auto result = simulate(); !result) return result;
        FrameCapture debug;
        debug.request();
        auto nested = debug.attach(commands);
        if (FrameCapture::world(commands)) return fail("World profile leaked into the frame debugger");
    }
    samples.finish(*runtime, [&](auto id) { return id == (*excluded)->id(); });
    if (FrameCapture::world(commands) || samples.regions.size() != 1 || !samples.regions[0].resident ||
        samples.items.size() != 2 || samples.items[0].name != "Slow" || samples.items[0].micros != 4 ||
        samples.items[0].lod != 2 || samples.items[0].triangles != 40 || !samples.items[1].collider)
        return fail("World profiler lost regions, per-object costs, filters or collider metadata");
    WorldPanel panel;
    Surface ui(*runtime);
    ui.begin(nullptr);
    panel.draw(ui, {0,0,820,180}, true);
    if (auto result = panel.tick(ui, *runtime, true, true, simulate); !result) return result;
    for (float x : {10.f, 55.f, 110.f, 190.f}) {
        ui.begin(nullptr);
        ui.mouse = {.x=x, .y=10, .pressed=true, .inside=true};
        panel.draw(ui, {0,0,820,180}, false);
        if (auto result = ui.finish(); !result) return result;
    }
    return panel.tick(ui, *runtime, true, true, [&]() -> Status {
        if (FrameCapture::world(commands)) return fail("Paused profiler still collecting world data");
        return {};
    });
}
}
