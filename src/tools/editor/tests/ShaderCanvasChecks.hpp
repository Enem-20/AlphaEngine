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
    auto context = [&](int mx, int my, bool right, bool hover = false) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(mx), .y=float(my), .pressed=!right && !hover, .inside=true};
        ui.gestures.pressed = hover ? 0 : right ? RightButton : LeftButton;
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
    context(board.x+458,board.y+251,false,true);
    if (!canvas.menu.active() || remembered != 2) return fail("Shader menu hover modified the graph");
    context(board.x+690,board.y+251,false);
    if (!graph.get(canvas.selected) || graph.get(canvas.selected)->x != 450-72 ||
        graph.get(canvas.selected)->y != 240-26 || remembered!=3)
        return fail("Shader insert lost the original zoomed menu position");

    canvas.reset(false);
    graph = original;
    const int source = graph.add(Shaders::Op::Color, 80, 220);
    const int target = graph.add(Shaders::Op::Multiply, 320, 60);
    remembered = 0;
    auto gesture = [&](int mx, int my, bool press, bool down, bool ctrl = false) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(board.x+mx),.y=float(board.y+my),.down=down,.pressed=press,
                    .released=!down,.inside=true};
        ui.gestures.control = ctrl;
        auto edit = [&](auto change) {
            auto previous = graph;
            change();
            if (previous != graph) ++remembered;
        };
        canvas.draw(ui, board, graph, message, edit, [&] { ++remembered; });
    };
    auto drag = [&](int x1, int y1, int x2, int y2) {
        gesture(x1,y1,true,true);
        gesture(x2,y2,false,true);
        gesture(x2,y2,false,false);
    };
    drag(217,73,328,101);
    if (graph.get(target)->inputs[0] != id || remembered != 1) return fail("Shader output drag failed");
    drag(328,101,328,122);
    if (graph.get(target)->inputs[0] || graph.get(target)->inputs[1] != id || remembered != 2)
        return fail("Shader input move was not a single change");
    drag(245,73,217,233);
    if (graph.get(target)->inputs[1] != source || remembered != 3) return fail("Shader cable source not moved");
    drag(328,122,457,73);
    drag(328,122,-10,200);
    gesture(328,122,true,true);
    gesture(545,260,false,true);
    if (!canvas.cancel()) return fail("Shader cable cancellation was ignored");
    gesture(545,260,false,false);
    if (graph.get(target)->inputs[1] != source || remembered != 3)
        return fail("Invalid or cancelled drop broke the shader cable");
    drag(328,122,545,260);
    if (graph.get(target)->inputs[1] || remembered != 4) return fail("Shader drag to detach failed");
    auto quick = [&](int pressX, int pressY, int releaseX, int releaseY) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(board.x+510), .y=float(board.y+200), .pressed=true, .released=true, .inside=true,
                    .pressX=float(board.x+pressX), .pressY=float(board.y+pressY),
                    .releaseX=float(board.x+releaseX), .releaseY=float(board.y+releaseY),
                    .hasEdgePositions=true, .pressInside=true, .releaseInside=true};
        canvas.draw(ui, board, graph, message, [](auto edit) { edit(); }, [&] { ++remembered; });
    };
    quick(217,73,328,101);
    if (graph.get(target)->inputs[0] != id) return fail("Shader lost press/release within a single frame");
    quick(245,73,525,200);
    if (graph.get(target)->inputs[0]) return fail("Shader lost a fast wire detach");
    drag(28,20,245,290);
    drag(104,68,134,88);
    if (remembered != 5 || graph.get(id)->x != 110 || graph.get(source)->x != 110 ||
        graph.get(source)->y != 240 || graph.get(target)->x != 320)
        return fail("Shader marquee failed to move just the selected group");
    gesture(135,248,true,true,true);
    gesture(135,248,false,false);
    canvas.removeSelection(graph);
    if (graph.get(id) || !graph.get(source) || !graph.get(target))
        return fail("Shader Ctrl selection or group removal failed");

    using Shaders::Op;
    using Shaders::WireNode;
    auto choices = [&](GraphPin pin) {
        std::vector<WireNode> list;
        WireNode::choices(graph, pin, [&](WireNode choice) { list.push_back(choice); });
        return list;
    };
    canvas.reset(true);
    graph = {};
    const int depth = graph.add(Op::Depth, 80, 60);
    auto options = choices({depth});
    if (options.size() != 1 || options[0].op != Op::Scene || options[0].port != 0)
        return fail("Shadow map offered a non-depth input");
    {
        Shaders::Canvas palette;
        palette.reset(true);
        palette.wire = depth;
        auto copy = graph;
        int changes{};
        auto edit = [&](auto apply) { ++changes; apply(); };
        palette.insert(copy,Op::Blur,board,edit);
        if (changes || copy != graph || palette.wire != depth)
            return fail("Incompatible palette pass consumed the wire or changed history");
        palette.insert(copy,Op::Scene,board,edit);
        const auto linked = palette.selected;
        if (changes != 1 || palette.wire || !copy.get(linked) || copy.get(linked)->inputs[0] != depth)
            return fail("Palette pass was not connected atomically");
        palette.wire = linked;
        palette.insert(copy,Op::Bloom,board,edit,1);
        auto* bloom = copy.first(Op::Bloom);
        if (changes != 2 || !bloom || bloom->inputs[0] || bloom->inputs[1] != linked)
            return fail("Palette ignored the selected port");
    }
    remembered = 0;
    quick(217,73,405,120);
    canvas.menu.draw(ui,nullptr);
    if (!canvas.menu.active() || graph.nodes.size() != 1)
        return fail("Opening drag selected or dismissed a shader menu item");
    context(board.x+418,board.y+130,false);
    auto* scene = graph.first(Op::Scene);
    if (!scene || scene->inputs[0] != depth || scene->x != 405-8 || scene->y != 120-37 ||
        canvas.menu.active() || remembered != 1 || !choices({depth}).empty())
        return fail("Dropping a depth wire did not create a single linked scene at the release point");
    const auto sceneId = scene->id;
    int bloom = 0;
    for (const auto& choice : choices({sceneId})) {
        if (!Shaders::render(choice.op) || choice.op == Op::Scene || choice.op == Op::Depth ||
            choice.op == Op::Screen || !Shaders::compatible(Op::Scene, choice.op, choice.port))
            return fail("Invalid image operation in render menu");
        if (choice.op == Op::Bloom) bloom |= 1 << choice.port;
    }
    if (bloom != 3) return fail("Bloom should allow both scene and glow");
    graph.remove(depth);
    drag(405,120,185,200);
    if (!canvas.menu.active()) return fail("Empty depth input did not offer creation");
    context(board.x+195, board.y+211, false);
    if (!graph.first(Op::Depth) || graph.get(sceneId)->inputs[0] != graph.first(Op::Depth)->id ||
        remembered != 2 || !choices({sceneId, 0}).empty())
        return fail("Reverse creation failed or offered replacement for an occupied input");

    canvas.reset(false);
    graph = original;
    remembered = 0;
    drag(217,73,384,85);
    if (!canvas.menu.active()) return fail("Missing shader node suggestions");
    context(board.x+12, board.y+12, false);
    if (canvas.menu.active() || remembered || graph != original || canvas.connecting())
        return fail("Cancelling wire creation mutated the graph");
    for (auto choice : choices({id})) {
        if (Shaders::render(choice.op) || Shaders::terminal(choice.op) ||
            !Shaders::compatible(Op::Color, choice.op, choice.port))
            return fail("Offered an incompatible node for a shader value");
    }
    drag(217,73,384,85);
    // The second row connects Checker.B instead of silently choosing A.
    context(board.x+394, board.y+85+22+10, false);
    auto* checker = graph.first(Op::Checker);
    if (!checker || checker->inputs[0] || checker->inputs[1] != id || remembered != 1)
        return fail("Wire creation ignored the selected shader input");
    while (graph.nodes.size() < Shaders::Graph::limit) graph.add(Op::Color, 0, 0);
    if (!choices({id}).empty()) return fail("Shader offered nodes at capacity");
    ui.begin(nullptr);
    return {};
}
}
