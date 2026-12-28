#pragma once

#include "FrameDebugger.hpp"

namespace Editor {
inline Status checkFrameDebugger(Surface& ui, Runtime& runtime) {
    FrameDebugger debugger;
    Box toolbar{185, 63, 390, 21};
    constexpr Box area{51, 88, 524, 105};
    auto click = [&](Box box, int x, int y, bool playing = true) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(box.x + x), .y = float(box.y + y), .pressed = true, .inside = true};
        debugger.draw(ui, toolbar, area, nullptr, playing);
    };
    auto& game = runtime.draw();
    auto current = [&] { return game.frame().capture; };
    if (current()) return fail("Unexpected frame capture on startup");
    click(toolbar, 10, 12, false);
    {
        auto scope = debugger.frame(runtime, false, false);
        if (current()) return fail("Frame debugger captured edit mode");
    }
    std::weak_ptr<const FrameCapture::Snapshot> lifetime;
    auto record = [&]() -> Status {
        click(toolbar, 10, 12);
        auto scope = debugger.frame(runtime, true, false);
        auto* capture = current();
        if (!capture || !capture->pending()) return fail("Capture button did not arm the next game frame");
        FrameCapture nested;
        nested.request();
        {
            auto inner = nested.attach(game);
            if (current() != &nested) return fail("Nested frame capture was not scoped");
        }
        if (current() != capture) return fail("Frame capture scope lost its parent");
        FrameCapture::Snapshot shot{GraphicsBackend::OpenGL33};
        shot.draws.push_back({FrameCapture::Kind::Mesh, "World", "Color", "Lit", {{"wood.png", 33, 256, 128}}, 1, 12});
        shot.draws.push_back({FrameCapture::Kind::Sprites, "UI", "screen", "Default", {{"Atlas 0"}}, 24, 48});
        lifetime = capture->publish(std::move(shot));
        if (!debugger.captured() || debugger.captured()) return fail("Expected a single game pause per capture");
        return {};
    };
    if (auto status = record(); !status) return status;
    if (current() || lifetime.expired()) return fail("Frame capture leaked outside the submission or lost its data");
    auto step = [&](Box box, int x, int y, unsigned visible) {
        click(box, x, y);
        auto scope = debugger.frame(runtime, true, true);
        auto* capture = current();
        return capture && capture->snapshot() && capture->visible() == visible &&
               capture->snapshot()->draws[0].textures[0].name == "wood.png";
    };
    if (!step(toolbar, 90, 12, 1) || !step(toolbar, 90, 12, 0) || !step(toolbar, 118, 12, 1) ||
        !step(toolbar, 150, 12, 2) || !step(area, 21, 30, 1) || !step(area, 21, 10, 0))
        return fail("Frame stepping, list selection or clear failed");
    {
        auto hidden = debugger.frame(runtime, true, true);
        if (current() || !lifetime.expired()) return fail("Leaving the debugger kept the scene frozen");
    }
    if (auto status = record(); !status) return status;
    click(area, 10, 100);
    {
        auto resumed = debugger.frame(runtime, true, false);
        if (current() || !lifetime.expired()) return fail("Resuming Play retained a captured frame");
    }
    if (auto status = record(); !status) return status;
    click(toolbar, 350, 12);
    if (!lifetime.expired()) return fail("Release retained the captured resources");
    toolbar.w = 60;
    if (auto status = record(); !status) return status;
    if (!step(area, 21, 10, 0) || !step(area, 21, 30, 1) || !step(area, 21, 50, 2))
        return fail("Narrow frame toolbar blocked draw call selection");
    click(toolbar, 30, 12);
    if (!lifetime.expired()) return fail("Narrow frame toolbar hid Release");
    toolbar.w = 130;
    if (auto status = record(); !status) return status;
    if (!step(toolbar, 10, 12, 1) || !step(toolbar, 35, 12, 2))
        return fail("Compact frame arrows did not step through the capture");
    debugger.close();
    if (!lifetime.expired() || debugger.active()) return fail("Stop did not reset Frame Debugger");
    ui.begin(nullptr);
    return ui.finish();
}
}
