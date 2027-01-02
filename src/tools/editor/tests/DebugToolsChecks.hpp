#pragma once

#include "DebugTools.hpp"
#include "DebugGeometry.hpp"
#include "GameBuildPlan.hpp"

namespace Editor {
inline Status checkRouteOverlay() {
    using Draw = Alpha::Engine::Authoring::DebugDraw;
    auto runtime = Runtime::create(Config{.workers=1, .headless=true});
    if (!runtime) return fail(runtime.error());
    auto actor = runtime->createObject("Walker");
    auto lens = runtime->createObject("Camera");
    if (!actor || !lens || !(*lens)->addComponent<Alpha::Engine::Camera3D>() ||
        !(*actor)->addComponent<Alpha::Engine::Physics::CharacterMotor>())
        return fail("Cannot build the route overlay scene");
    (*actor)->transform().position = {0,0,-5};
    struct Replay {
        std::uint64_t id;
        bool playing() const { return true; }
        void npcRoutes(const std::function<void(std::uint64_t, std::span<const Vec3>)>& visit) const {
            constexpr Vec3 route[]{{1,0,-5}, {1,1,-5}};
            visit(id, route);
        }
    } replay{(*actor)->id()};
    struct { int canvasWidth{320}, canvasHeight{240}; } scene;
    GameFrame frame;
    frame.begin();
    Draw draw;
    auto paint = [&] { DebugGeometry::playing(draw, *runtime, replay, scene); };
    draw.begin(frame, 0, 0, 320, 240, Draw::Paths | Draw::Colliders);
    draw.withLayers(Draw::Paths, paint);
    if (draw.size() != 2 || !draw.enabled(Draw::Colliders)) return fail("NPC route or layer mask lost");
    draw.withLayers(Draw::Colliders, paint);
    if (draw.size() <= 2) return fail("Motor capsule missing from overlay");
    draw.begin(frame, 0, 0, 320, 240, Draw::Paths, (*lens)->id());
    paint();
    if (draw.size()) return fail("Route ignored the entity filter");
    auto path = AiDebugger::routeFor(replay, replay.id);
    if (path.count != 2 || path.next.x != 1 || path.next.z != -5 ||
        AiDebugger::routeFor(replay, (*lens)->id()).count ||
        AiDebugger::action(AI::Npc::Mode::Investigate) != "Investigate")
        return fail("AI debugger returned the wrong action or cached path");
    auto target = (*lens)->id();
    AI::Npc agent;
    agent.mode = AI::Npc::Mode::Pursuit;
    agent.focus = {target, {0,0,-4}, 0, AI::Observation::Sight};
    if (!(*actor)->addComponent<AI::Npc>(agent) || !(*actor)->addComponent<AI::Patrol>() ||
        !(*lens)->addComponent<AI::NpcTarget>()) return fail("Cannot create AI debugger fixture");
    Surface ui(*runtime);
    AiDebugger ai;
    EcsPanel ecs;
    DebugDrawPanel geometry;
    auto click = [&](int x) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = 9, .pressed = true, .inside = true};
        return ai.draw(ui, {0,0,300,22}, {0,26,660,250}, *runtime, replay, ecs, geometry);
    };
    if (click(20) || ecs.selected() != replay.id || !geometry.enabled(Draw::Paths) || click(94) != target)
        return fail("AI debugger did not select the NPC, overlay or target");
    if (auto s = runtime->destroyObject(target); !s) return s;
    if (click(94)) return fail("AI debugger selected an unloaded target");
    if (auto s = runtime->destroyObject(replay.id); !s) return s;
    if (click(94) || ecs.selected()) return fail("AI debugger retained a destroyed NPC");
    return ui.finish();
}

inline Status checkDebugTools(Surface& ui, Runtime& runtime, auto& play) {
    if (auto result = checkRouteOverlay(); !result) return result;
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
    for (auto key : {"CodeDebugger","DebugDraw","ECSDebugger","FrameDebugger","SimulationDebugger","AIDebugger"})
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
