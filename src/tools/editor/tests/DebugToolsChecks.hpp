#pragma once

#include "DebugTools.hpp"
#include "GameBuildPlan.hpp"

namespace Editor {
inline Status checkDebugTools(Surface& ui, Runtime& runtime, auto& play) {
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    GameFrame frame;
    frame.begin();
    Draw draw;
    draw.begin(frame, 30, 70, 160, 100, Draw::Colliders, 17);
    if (!draw.accepts(17) || draw.accepts(18) || draw.enabled(Draw::Bounds) || !draw.enabled(Draw::Colliders))
        return fail("Debug drawing filter does not match the selection");
    draw.projection({110,120},{10,-10});
    draw.line({-30,0},{30,0},0xffcc88);
    draw.line({-30,8},{30,8},0xffcc88);
    draw.line({0,0},{0,0},0);
    draw.line({0,0},{INFINITY,0},0);
    if (draw.size() != 1) return fail("Invalid debug line clipping");
    draw.capsule({0,0},{6,2},0xabcdef);
    draw.box({0,0},{9,7},0xabcdef,.3f);
    draw.cone({0,0},{1,0},4,1,0xabcdef);
    if (draw.size() < 60) return fail("Incomplete debug shapes");
    for (unsigned i = 0; i < draw.capacity; ++i) draw.line({-20,1},{1,1},0);
    const auto content = frame.frame();
    if (content.count != draw.capacity) return fail("Unbounded debug geometry");
    for (unsigned i = 0; i < content.count; ++i)
        for (auto p : content.commands[i].points)
            if (p.x < 30 || p.x >= 190 || p.y < 70 || p.y >= 170) return fail("Geometry leaked outside the viewport");
    DebugTools tools;
    for (auto key : {"CodeDebugger","DebugDraw","ECSDebugger","FrameDebugger"})
        if (!tools.show(key)) return fail("Debugger menu command not handled");
    auto& points = tools.code.session.markers;
    points.toggle("x.cpp",3);
    points.toggle("x.lua",2);
    points.toggle("data.json",2);
    points.toggle("x.lua",0);
    points.toggle("x.cpp",3);
    if (!points.changed || points.points.size() != 1 || !points.points.at("x.lua").contains(2))
        return fail("Unexpected source markers");
    bool start = false;
    tools.show("DebugDraw");
    auto click = [&](int x, int y, int width = 670) {
        ui.begin(nullptr);
        tools.beginFrame();
        const bool choosing = tools.choosing();
        PointerState mouse{.x=float(x),.y=float(y),.pressed=true,.inside=true};
        ui.mouse = choosing ? PointerState{} : mouse;
        tools.draw(ui,{90,300,width,185},nullptr,runtime,play,false,true,false,[&] { start = true; },[](auto&,int) {});
        ui.mouse = mouse;
        ui.mouse.pressed = choosing;
        tools.drawMenus(ui,nullptr);
        return tools.choosing();
    };
    if (!click(110,309) || click(110,431) || !click(365,309) || click(365,358) ||
        tools.code.launch.embedded || start)
        return fail("Debug mode or output menu failed on the shared toolbar");
    if (click(230,334) || start || click(230,309) || !start)
        return fail("Debug game button was not on the mode row");
    start = false;
    if (!click(238,309,230) || click(238,335,230) || !tools.code.launch.embedded || start ||
        click(197,309,230) || !start)
        return fail("Compact debug launch options or start button missing");
    if (!click(110,309,230) || click(110,406,230) || click(110,335,230) || !tools.geometry.enabled() ||
        click(246,309,230) || tools.geometry.enabled())
        return fail("Compact debugger mode menu or layer controls lost their anchor");
    ui.begin(nullptr);
    return ui.finish();
}
}
