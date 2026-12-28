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
    draw.circle({0,0},2,0xabcdef);
    draw.capsule({0,0},{6,2},0xabcdef);
    draw.capsule({0,0},{2,6},0xabcdef);
    draw.circle({0,5},2,0xabcdef);
    draw.circle({0,8},2,0xabcdef);
    using Pixel = Alpha::Engine::DrawCommand::Point;
    auto pixels = [&](unsigned index, std::initializer_list<Pixel> expected) {
        return std::ranges::equal(frame.frame().commands[index].points,expected,
                                  [](Pixel a, Pixel b) { return a.x == b.x && a.y == b.y; });
    };
    if (draw.size() != 129 || !pixels(0,{{31,119},{188,119},{188,121},{31,121}})
        || !pixels(1,{{129,120},{129,117},{131,117},{131,120}})
        || !pixels(41,{{130,129},{132,129},{132,131},{130,131}})
        || !pixels(57,{{90,111},{88,111},{88,109},{90,109}})
        || !pixels(75,{{119,100},{119,98},{121,98},{121,100}})
        || !pixels(91,{{101,140},{101,142},{99,142},{99,140}})
        || !pixels(109,{{91,71},{91,73},{89,73},{89,71}}))
        return fail("Debug shape pixels changed after projection or clipping");
    draw.box({0,0},{9,7},0xabcdef,.3f);
    draw.cone({0,0},{1,0},4,1,0xabcdef);
    if (draw.size() != 167) return fail("Incomplete debug shapes");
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
    DebugBreakpointGroup<DebugSources::native> native;
    DebugBreakpointGroup<DebugSources::lua> lua;
    if (native.collect(points) || !lua.collect(points)) return fail("Lua marker sent to GDB");
    points.toggle("move.cpp", 16);
    if (!native.collect(points) || lua.collect(points)) return fail("C++ marker sent to Lua");
    points.toggle("x.lua", 7);
    if (native.collect(points) || !lua.collect(points) || native.points().size() != 1)
        return fail("Lua edit invalidated the C++ breakpoint");
    DebugLocalSelection selection;
    const DebugVariable vars[]{{"score", "1"}, {"score", "2"}};
    selection.select({7, 1, true}, 1);
    if (selection.resolve({7, 1, true}, vars) != &vars[1] || selection.resolve({7, 2, true}, vars))
        return fail("Shadowed local resolved to the wrong slot or frame");
    selection.select({7, 1, true}, 0);
    if (selection.resolve({8, 1, true}, vars)) return fail("Local selection survived a new stop");
    selection.select({8, 1, true}, 0);
    if (selection.resolve({8, 1, false}, vars)) return fail("Local selection leaked to another debugger");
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
