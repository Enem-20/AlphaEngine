#pragma once
#include "ShaderCanvas.hpp"

namespace Editor {
inline Status checkShaderCanvas(Surface& ui) {
    constexpr Box board{160, 68, 640, 380};
    Shaders::Graph graph;
    const int id = graph.add(Shaders::Op::Color, 80, 60);
    const auto original = graph;
    Shaders::Canvas canvas;
    std::string message;
    int remembered = 0;
    auto frame = [&](float x, float y, float wheel = 0, bool press = false, bool down = false,
                     bool middle = false, bool held = false) {
        ui.begin(nullptr);
        ui.mouse = {.x=x, .y=y, .down=down, .pressed=press, .inside=true};
        ui.gestures.wheelX = x;
        ui.gestures.wheelY = y;
        ui.gestures.wheel = wheel;
        ui.gestures.rows = int(-3 * wheel);
        ui.gestures.pressed = middle ? MiddleButton : 0;
        ui.gestures.held = held ? MiddleButton : 0;
        canvas.draw(ui, board, graph, message, [](auto edit) { edit(); }, [&] { ++remembered; });
    };
    // Trackpads provide fractional values even before one full list row accumulates.
    ui.begin(nullptr);
    ui.gestures = {.wheel=.25f,.wheelX=200,.wheelY=140};
    if (ui.zoomSteps(board) != .25f || ui.scroll(board) != 0)
        return fail("Zoom used the rounded list row count");
    ui.gestures = {.wheel=-1,.wheelX=200,.wheelY=140,.rows=3};
    if (ui.zoomSteps(board) >= 0 || ui.scroll(board) <= 0)
        return fail("Wheel direction confused list scrolling with zoom");
    // Aim directly at the output socket on a board with a nonzero origin.
    constexpr float x = board.x + 80 + 137, y = board.y + 60 + 13;
    frame(board.x - 8, y, 3);
    if (canvas.percent() != 100) return fail("Sidebar wheel zoomed the shader graph");
    frame(x, y, 20);
    frame(x, y, 0, true);
    if (canvas.percent() != 200 || canvas.wire != id)
        return fail("Shader graph wheel lost its anchor at the output socket");
    frame(x, y, -20);
    if (canvas.percent() != 35) return fail("Shader graph zoom limit failed");
    canvas.resetView();
    frame(x, y, 0, false, false, true, true);
    frame(x + 64, y + 80, 0, false, false, false, true);
    frame(x + 64, y + 80, 0, true);
    if (canvas.wire || graph != original || remembered)
        return fail("Shader graph pan or zoom edited the document");
    canvas.resetView();
    frame(x, y, 20);
    frame(x - 90, y, 0, true, true);
    frame(x - 50, y + 12, 0, false, true);
    if (graph.get(id)->x != 100 || graph.get(id)->y != 66 || remembered != 1)
        return fail("Shader node drag used screen pixels instead of graph coordinates");
    auto context = [&](int mx, int my, bool right) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(mx), .y=float(my), .pressed=!right, .inside=true};
        ui.gestures.pressed = right ? RightButton : LeftButton;
        auto edit = [&](auto change) { change(); ++remembered; };
        auto choice = canvas.menu.overlay(ui, nullptr, [&](Window*) {
            canvas.draw(ui, board, graph, message, edit, [&] { ++remembered; });
        });
        canvas.apply(choice, graph, edit);
    };
    canvas.reset(false);
    graph = original;
    int owner = graph.add(Shaders::Op::Multiply, 320, 60, id);
    remembered = 0;
    context(board.x+245,board.y+73,true);
    if (!canvas.menu.active() || canvas.selected!=owner || remembered)
        return fail("Shader wire menu targeted the wrong input");
    context(board.x+255,board.y+85,false);
    if (graph.get(owner)->inputs[0] || remembered!=1 || canvas.menu.active())
        return fail("Shader wire menu did not detach exactly one input");
    // A render pass in the other tab occupies the same position as Color.
    int pass = graph.add(Shaders::Op::Blur,80,60);
    canvas.reset(true);
    context(board.x+130,board.y+70,true);
    if (canvas.selected != pass) return fail("Render graph menu hit a hidden shader node");
    context(board.x+146,board.y+70+3*22+12,false);
    if (canvas.selected == pass || graph.nodes.back().op != Shaders::Op::Blur || remembered!=2)
        return fail("Render graph menu failed to duplicate the clicked pass");
    canvas.reset(false);
    frame(board.x+450,board.y+240,20);
    context(board.x+450,board.y+240,true);
    context(board.x+458,board.y+251,false);
    context(board.x+458,board.y+251,false);
    if (!graph.get(canvas.selected) || graph.get(canvas.selected)->x != 450-72 ||
        graph.get(canvas.selected)->y != 240-26 || remembered!=3)
        return fail("Shader insert lost the original zoomed menu position");
    ui.begin(nullptr);
    return {};
}
}
