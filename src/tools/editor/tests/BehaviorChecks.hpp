#pragma once
#include "BehaviorDebugger.hpp"
#include "BehaviorGraph.hpp"
#include "BehaviorStudio.hpp"

namespace Editor {
inline Status checkBehaviorInteractions(Surface& ui) {
    using namespace Behavior;
    BehaviorStudio studio;
    auto& graph = studio.doc_.value;
    graph.nodes = {{Constant, 40, 40}, {Constant, 40, 160}, {Add, 380, 40, {0, 1, -1}},
                   {Native, 720, 40, {2, -1, -1}, "Half"}, {Not, 380, 230}, {Boolean, 40, 280}};
    studio.inspector_.catalog.add(Native, "Half", {"Half.hpp", Kind::Number, {{Kind::Number, "x"}}});
    const auto original = graph;
    enum Phase { Press, Hold, Release, Click };
    auto frame = [&](int x, int y, Phase phase, bool ctrl = false, bool shift = false, Key key = Key::Unknown) {
        ui.begin(nullptr);
        const bool held = phase == Press || phase == Hold;
        ui.mouse = {.x = float(x + 10), .y = float(y + 92), .down = held, .pressed = phase == Press || phase == Click,
                    .released = phase == Release || phase == Click, .inside = true};
        ui.gestures.held = held ? LeftButton : 0;
        ui.gestures.control = ctrl;
        ui.gestures.shift = shift;
        std::vector<TextInput::Input> keys;
        if (key != Key::Unknown) keys.push_back({{key}});
        studio.draw(ui, keys, nullptr, 0);
    };
    auto drag = [&](int x, int y, int endX, int endY, bool ctrl = false, bool shift = false) {
        frame(x, y, Press, ctrl, shift);
        frame(endX, endY, Hold);
        frame(endX, endY, Release);
    };
    auto undo = [&] {
        frame(235, -74, Click); // toolbar Undo
        return graph == original && !studio.doc_.undo();
    };
    auto selected = [&](std::initializer_list<int> ids) { return std::ranges::equal(ids, studio.selection_.ids()); };

    drag(12, 18, 302, 225);
    if (!selected({0, 1})) return fail("ECS marquee missed a node");
    frame(420, 52, Click, false, true);
    frame(80, 170, Click, true);
    if (!selected({0, 2})) return fail("ECS Shift/Ctrl click lost the primary selection");
    drag(360, 20, 640, 140, true);
    drag(20, 137, 304, 223, false, true);
    if (!selected({0, 1})) return fail("ECS Ctrl/Shift marquee used the evolving selection");
    frame(84, 52, Press);
    frame(103, 72, Hold);
    if (graph != original) return fail("ECS move preview changed the document");
    frame(103, 72, Hold, false, false, Key::Escape);
    frame(103, 72, Release);
    if (graph != original || !selected({0, 1}) || studio.doc_.undo()) return fail("ECS Esc committed a move");
    drag(84, 52, 103, 72);
    if (graph.nodes[0].x != 59 || graph.nodes[1].y != 180 || graph.nodes[2].x != 380 || !undo())
        return fail("ECS group move was not one undo step");
    drag(12, 18, 302, 225);
    frame(12, 18, Hold, false, false, Key::Delete);
    if (graph.nodes.size() != 4 || graph.nodes[0].inputs != std::array{-1, -1, -1} ||
        graph.nodes[1].inputs[0] != 0 || !undo()) return fail("ECS group delete failed to remap wires or undo");

    drag(305, 81, 287, 201); // source end of the horizontal cable
    if (graph.nodes[2].inputs[0] != 1 || !undo()) return fail("ECS cable source drag failed");
    drag(360, 81, 381, 103);
    if (graph.nodes[2].inputs != std::array{-1, 0, -1} || !undo()) return fail("ECS cable destination drag failed");
    drag(381, 81, 381, 271); // incompatible boolean input
    drag(381, 81, 967, 81);  // would close a cycle through Half
    drag(381, 81, 405, 49);  // body, not a pin
    drag(381, 81, -30, 350); // outside canvas
    frame(381, 81, Press);
    frame(340, 410, Hold, false, false, Key::Escape);
    frame(340, 410, Release);
    if (graph != original || studio.doc_.undo()) return fail("ECS invalid or cancelled drag lost a wire");
    drag(360, 81, 340, 410);
    if (graph.nodes[2].inputs[0] != -1 || !undo()) return fail("ECS empty drop did not detach one wire");
    drag(287, 321, 381, 271);
    if (graph.nodes[4].inputs[0] != 5 || !undo()) return fail("ECS output drag failed");
    drag(381, 271, 287, 321);
    if (graph.nodes[4].inputs[0] != 5 || !undo()) return fail("ECS empty input drag failed");
    const CanvasLayout layout(graph, studio.inspector_.catalog);
    if (layout.hit(graph, 721, 103).pin.input()) return fail("ECS hit a hidden call input");
    frame(287, 81, Click);
    frame(721, 81, Click);
    if (graph.nodes[3].inputs[0] != 0 || !undo()) return fail("ECS click wiring to a C++ call failed");
    frame(721, 81, Click);
    if (graph.nodes[3].inputs[0] != -1 || !undo()) return fail("ECS click disconnect failed");

    // The menu must offer concrete compatible ports, including non-first
    // function arguments, and leave the graph untouched until a choice.
    const auto& catalog = studio.inspector_.catalog;
    studio.inspector_.catalog.add(Native, "Ready", {"Ready.hpp", Kind::Boolean,
                                                  {{Kind::Integer, "id"}, {Kind::Boolean, "active"}}});
    drag(287, 321, 340, 410);
    if (!studio.menu_.active() || !studio.insertion_ || graph != original)
        return fail("Dropping a new ECS wire did not open a non-mutating menu");
    bool ready{};
    for (const auto& option : studio.insertion_->options) {
        if (option.pin < 0 || !accepts(option.node, option.pin, Kind::Boolean, catalog))
            return fail("ECS menu offered an incompatible input");
        ready |= option.node.op == Native && option.node.field == "Ready" && option.pin == 1;
    }
    frame(15, 15, Click); // dismiss
    if (!ready || studio.menu_.active() || studio.insertion_ || graph != original || studio.doc_.undo())
        return fail("ECS menu missed a dynamic input or dismissal changed the graph");

    drag(287, 81, 340, 410);
    frame(350, 420, Hold); // Values
    frame(580, 442, Click); // Add / B
    if (graph.nodes.size() != 7 || graph.nodes.back().op != Add ||
        graph.nodes.back().inputs != std::array{-1, 0, -1} ||
        graph.nodes.back().x != 339 || graph.nodes.back().y != 347 || !undo())
        return fail("ECS create from output missed the chosen input or was not one undo step");
    drag(381, 271, 340, 410); // free Not input
    if (!studio.menu_.active() || !studio.insertion_) return fail("Empty ECS input did not offer nodes");
    for (const auto& option : studio.insertion_->options)
        if (option.pin >= 0 || resultKind(option.node, studio.fields_, catalog) != Kind::Boolean)
            return fail("ECS input menu offered an incompatible output");
    frame(350, 420, Hold); // Values
    frame(580, 420, Click); // Greater
    if (graph.nodes.size() != 7 || graph.nodes.back().op != Greater || graph.nodes[4].inputs[0] != 6 ||
        graph.nodes.back().x != 93 || graph.nodes.back().y != 369 || !undo())
        return fail("ECS create from input did not wire and undo atomically");
    drag(381, 81, 340, 410);
    if (studio.menu_.active() || graph.nodes[2].inputs[0] != -1 || !undo())
        return fail("ECS menu stole a connected input's detach gesture");

    studio.fields_ = {{"Actor.hp", {"Actor", "hp", "components/Actor.hpp", true}},
                      {"Actor.speed", {"Actor", "speed", "components/Actor.hpp"}}};
    graph.nodes = {{Read, 40, 40, {-1, -1, -1}, "Actor.hp"},
                   {Write, 380, 40, {0, -1, -1}, "Actor.hp"}};
    const WireInsertion writes({0}, graph, studio.fields_, catalog, "Demo");
    bool foundWrite{};
    for (const auto& option : writes.options) {
        if (option.node.op != Write && option.node.op != OtherWrite) continue;
        if (option.node.field != "Actor.speed") return fail("ECS menu offered an occupied field");
        foundWrite |= option.node.op == Write;
    }
    studio.append({OtherWrite});
    if (!foundWrite || graph.nodes.back().field != "Actor.speed" || studio.canAdd(Write) ||
        studio.canAdd(OtherWrite) || !studio.doc_.undo()) return fail("ECS write availability differs by menu");
    studio.reset();

    graph.nodes = {{Argument}, {Constant}, {Add, 0, 0, {1, 1, -1}}, {Store, 0, 0, {2, -1, -1}, "Result"}};
    const WireInsertion locals({0}, graph, studio.fields_, catalog, "Demo");
    for (const auto& option : locals.options)
        if (option.node.op == Store || option.node.op == Write || option.node.op == Native)
            return fail("ECS suggested an invalid use of a function argument");
    studio.rewire({}, {2, 0}, 0);
    if (graph.nodes[2].inputs[0] != 1 || studio.doc_.undo()) return fail("ECS argument escaped through Add");
    graph.nodes[2].inputs[0] = 0;
    if (Compiler::generate(graph, studio.fields_, "Demo", catalog)) return fail("ECS accepted an escaped argument");

    {
        BehaviorStudio draft;
        auto& g = draft.doc_.value;
        auto& exports = draft.inspector_.catalog;
        exports.add(Native, "Double", {"Math.hpp", Kind::Number, {{Kind::Number, "x"}}});
        exports.add(Subgraph, "Half", {"Half.graph.hpp", Kind::Number, {{Kind::Number, "x"}}});
        auto offers = [&](GraphPin pin, Op op) {
            const WireInsertion menu(pin, g, {}, exports, "Example");
            return std::ranges::any_of(menu.options, [&](const auto& item) { return item.node.op == op; });
        };
        for (auto op : {Native, Subgraph}) {
            g.nodes = {{Argument}};
            if (!offers({0}, op)) return fail("ECS hid a reusable call before Return");
            g.nodes.push_back({op, 0, 0, {-1, -1, -1}, op == Native ? "Double" : "Half"});
            if (!offers({1, 0}, Argument)) return fail("ECS hid Argument from a reusable call input");
            draft.rewire({}, {1, 0}, 0);
            if (g.nodes[1].inputs[0] != 0 || !draft.canAdd(ReturnValue) || !offers({1}, ReturnValue) ||
                offers({1}, Function) || offers({1}, Store))
                return fail("ECS draft scope disagreed with the subgraph compiler");
            g.nodes.push_back({ReturnValue});
            draft.rewire({}, {2, 0}, 1);
            const auto created = Compiler::generate(g, {}, "Example", exports);
            g.nodes[1].inputs[0] = -1;
            draft.rewire({}, {1, 0}, 0);
            if (!created || Compiler::generate(g, {}, "Example", exports) != created)
                return fail("ECS subgraph generation depends on wiring order");
        }

        auto& call = exports.functions.at({Native, "Double"});
        g.nodes = {{Integer}, {Native, 0, 0, {0, -1, -1}, "Double"}};
        for (bool outputChanged : {false, true}) {
            call.output = outputChanged ? Kind::Integer : Kind::Number;
            call.args[0].first = outputChanged ? Kind::Number : Kind::Integer;
            if (draft.canAdd(ReturnValue) || offers({1}, ReturnValue))
                return fail("ECS offered Return for an incompatible external signature");
            g.nodes.push_back({ReturnValue, 0, 0, {1, -1, -1}});
            const CanvasLayout changed(g, exports);
            if (changed.items[1].invalid != unsigned(!outputChanged) ||
                changed.items[2].invalid != unsigned(outputChanged) ||
                Compiler::generate(g, {}, "Example", exports))
                return fail("ECS did not isolate the changed subgraph call port");
            const GraphPin stale = outputChanged ? GraphPin{2, 0} : GraphPin{1, 0};
            const int old = std::exchange(g.nodes[stale.node].inputs[0], -1);
            draft.rewire({}, stale, old);
            if (g.nodes[stale.node].inputs[0] != -1)
                return fail("ECS accepted a stale subgraph call port");
            g.nodes[stale.node].inputs[0] = old;
            g.nodes.pop_back();
        }
    }

    graph.nodes = {{Constant, 40, 40}, {Constant, 40, 160}, {Native, 380, 40, {0, 1, -1}, "Half"},
                   {Store, 720, 40, {2, -1, -1}, "Result"}};
    auto& signature = studio.inspector_.catalog.functions.at({Native, "Half"});
    signature.args = {{Kind::Number, "x"}, {Kind::Number, "y"}};
    if (!Compiler::generate(graph, studio.fields_, "Demo", catalog)) return fail("Invalid ECS signature fixture");
    const auto beforeRefresh = graph;
    signature.args = {{Kind::Boolean, "x"}};
    signature.output = Kind::Boolean;
    frame(420, 52, Click);
    const CanvasLayout refreshed(graph, catalog, studio.fields_);
    if (refreshed.items[2].invalid != 3 || refreshed.items[3].invalid != 1 ||
        refreshed.hit(graph, 381, 103).pin != GraphPin{2, 1} || graph != beforeRefresh ||
        Compiler::generate(graph, studio.fields_, "Demo", catalog))
        return fail("ECS signature change hid or silently modified stale wires");
    frame(ui.width - 270, 113, Click); // Disconnect invalid wires
    if (graph.nodes[2].inputs != std::array{-1, -1, -1} || graph.nodes[3].inputs[0] != -1 ||
        !studio.doc_.undo() || graph != beforeRefresh || studio.doc_.undo())
        return fail("ECS signature repair did not restore all connections in one Undo");
    studio.reset();

    graph.nodes = {{Boolean, 40, 40}, {Visible, 380, 40, {0, -1, -1}, "Hud#hp"}};
    frame(420, 52, Click);
    frame(ui.width - 270, 83, Click); // widget address
    ui.begin(nullptr);
    studio.draw(ui, {{{}, "Hud##hp"}, {{Key::Enter}}}, nullptr, 0);
    if (!studio.typing() || graph.nodes[1].field != "Hud#hp" || studio.doc_.undo())
        return fail("ECS inspector committed an invalid widget address");
    frame(0, 0, Hold, false, false, Key::Escape);
    // Exercise the Trace controls without relying on the current dock width.
    auto recorder = std::make_shared<Alpha::Engine::BehaviorTrace::Recorder>();
    Debugger debugger;
    using LiveTrace = Alpha::Engine::BehaviorTrace;
    debugger.trace(recorder, [](std::uint64_t, const Graph&) -> LiveTrace::Inspector {
        return [](std::uint64_t, const LiveTrace::Sample*, LiveTrace::Output) noexcept {
            return LiveTrace::Decision{LiveTrace::Command::Detach};
        };
    });
    debugger.identify("Overlay.ecs.json", graph);
    debugger.toggle();
    auto id = Program::signature(graph, "Overlay");
    std::uint64_t key{};
    if (!id || std::from_chars(id->data(), id->data() + id->size(), key, 16).ec != std::errc{})
        return fail("No graph signature for trace buttons");
    auto clickTrace = [&](int x, int y) {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = true, .released = true, .inside = true};
        debugger.draw(ui, {0, 0, 276, 252}, false, 1, &graph);
    };
    clickTrace(60, 40);
    clickTrace(60, 68);
    auto* sample = recorder->begin(key, 4);
    if (!sample || recorder->node() != 1) return fail("Trace did not arm the selected node");
    recorder->mark(*sample, 0, 5, 400);
    recorder->mark(*sample, 1, 1, 20);
    if (!recorder->takePause()) return fail("Break on hit ignored the selected node");
    clickTrace(110, 125);
    if (debugger.takeFocus() != 0) return fail("Trace did not select the first step");
    clickTrace(110, 125);
    if (debugger.takeFocus() != 1) return fail("Trace did not advance");
    clickTrace(200, 125);
    if (debugger.takeFocus() != 0) return fail("Trace did not find the longest interval");
    clickTrace(225, 68); // Switch Frame to Live
    clickTrace(60, 68);
    sample = recorder->begin(key, 4);
    if (!sample || !recorder->live()) return fail("Live graph inspector was not armed");
    recorder->mark(*sample, 1, 1, 20);
    if (!recorder->takeWait() || recorder->takePause() || recorder->recording(key))
        return fail("Live graph detach left the game paused or the breakpoint armed");
    ui.begin(nullptr);
    return {};
}

inline Alpha::Engine::Status checkBehaviorLogic() {
    using namespace Behavior;
    using Trace = Alpha::Engine::BehaviorTrace;
    Catalog calls;
    calls.functionsIn(Native, "Level.hpp", "// @graph\ninline float Gain(float x, float y) { return x*y; }\n");
    calls.functionsIn(Script, "Level.lua", "-- @graph\nfunction Gain(x, y) return x*y end");
    calls.add(Subgraph, "Half", {"Half.graph.hpp", Kind::Number, {{Kind::Number, "x"}}});
    Graph child;
    child.nodes = {{Argument}, {Constant}, {Native, 0, 0, {0, 1, -1}, "Gain"}, {ReturnValue, 0, 0, {2, -1, -1}}};
    auto exported = Compiler::generate(child, {}, "Half", calls);
    if (!exported || !exported->contains("inline float sub_Half") || exported->contains("Selection<"))
        return fail("Invalid subgraph export");
    child.nodes[2] = {Subgraph, 0, 0, {0, -1, -1}, "Half"};
    child.erase(1);
    if (Compiler::generate(child, {}, "Half", calls)) return fail("Recursive subgraph call");
    Graph actions;
    actions.nodes = {{Constant},
                     {Subgraph, 0, 0, {0, -1, -1}, "Half"},
                     {Script, 0, 0, {0, 1, -1}, "Gain"},
                     {Boolean},
                     {Integer},
                     {Animate, 0, 0, {4, 2, 3}},
                     {Behavior::Sound, 0, 0, {2, 3, -1}},
                     {Velocity2D, 0, 0, {1, 2, 3}},
                     {Visible, 0, 0, {3, -1, -1}, "Hud#title"},
                     {Store, 0, 0, {4, -1, -1}, "Health", 1, Kind::Integer}};
    auto generated = Compiler::generate(actions, {}, "Demo", calls);
    auto encoded = actions.encode();
    if (!generated || !generated->contains("lua0.invoke") || !generated->contains("::GraphCalls::Gain") ||
        !generated->contains("Physics::RigidBody2D") || !generated->contains("runtime.ui().widget") ||
        !generated->contains("int var_Health") || !encoded || Graph::parse(*encoded).value_or(Graph{}) != actions)
        return fail("Typed graph or Lua fallback generation failed");
    actions.nodes[9].inputs[0] = 3;
    if (Compiler::generate(actions, {}, "Demo", calls)) return fail("Boolean wired to integer");
    actions.nodes[9].inputs[0] = 4;
    actions.nodes[8].field = "Hud#bad\"key";
    if (Compiler::generate(actions, {}, "Demo", calls)) return fail("Invalid widget address");
    for (const auto* address : {"#hp", "Hud#", "Hud##hp", "Hud#space here"}) {
        actions.nodes[8].field = address;
        if (WidgetAddress::parse(address) || Compiler::generate(actions, {}, "Demo", calls))
            return fail("ECS screen#widget validation differs from generation");
    }
    Bindings fields{{"Actor.hp", {"Actor", "hp", "components/Actor.hpp", true}},
                    {"Peer.energy", {"Peer", "energy", "components/Peer.hpp"}}};
    Graph graph;
    graph.nodes = {{Argument},
                   {Constant},
                   {Add, 0, 0, {0, 1, -1}},
                   {Function, 0, 0, {2, -1, -1}},
                   {Read, 0, 0, {-1, -1, -1}, "Actor.hp"},
                   {Repeat, 0, 0, {3, 4, -1}, "", 3},
                   {Every, 0, 0, {-1, -1, -1}, "", 2},
                   {Index},
                   {OtherRead, 0, 0, {7, -1, -1}, "Peer.energy"},
                   {Call, 0, 0, {3, 8, -1}},
                   {OnStart},
                   {OtherWrite, 0, 0, {9, 7, 10}, "Peer.energy"},
                   {Write, 0, 0, {5, 6, -1}, "Actor.hp"}};
    auto code = Compiler::generate(graph, fields, "Pulse");
    auto data = graph.encode();
    if (!data || Graph::parse(*data).value_or(Graph{}) != graph || !code || !code->contains("step < 3") ||
        !code->contains("firstUpdate") || !code->contains("ComponentMatch::All, Components::Actor>") ||
        !code->contains("target11 && v10") || !code->contains("target11 = target8;") || code->contains("auto lookup") ||
        !code->contains("trace.mark(12, v12)") || !code->contains("trace.inspect(4, v4)") ||
        !code->contains("trace.inspect(5, v5)") || code->contains("trace.inspect(12, v12)"))
        return fail("Invalid graph event, function, loop or actor code");
    Graph large;
    large.nodes = {{Argument}, {Constant}};
    for (int i = 2; i < Graph::limit - 3; ++i)
        large.nodes.push_back({Add, 0, 0, {i == 2 ? 0 : i - 1, 1, -1}});
    large.nodes.push_back({Function, 0, 0, {Graph::limit - 4, -1, -1}});
    large.nodes.push_back({Call, 0, 0, {Graph::limit - 3, 1, -1}});
    large.nodes.push_back({Write, 0, 0, {Graph::limit - 2, -1, -1}, "Actor.hp"});
    auto wide = Compiler::generate(large, fields, "LongChain");
    auto serialized = large.encode();
    if (!wide || !wide->contains("trace.mark(255, v255)") || !serialized ||
        Graph::parse(*serialized).value_or(Graph{}) != large)
        return fail("Graph lost a dependency across a 64-node boundary");
    large.nodes.push_back({Constant});
    if (large.order()) return fail("Accepted an oversized graph");
    auto invalid = graph;
    invalid.nodes[5].number = 129;
    if (invalid.order()) return fail("Accepted unbounded loop");
    invalid = graph;
    invalid.nodes[6].number = 1.5f;
    if (invalid.order()) return fail("Accepted fractional event interval");
    invalid = graph;
    invalid.nodes[12].inputs[1] = 0;
    if (Compiler::generate(invalid, fields, "Pulse")) return fail("Function argument escaped its scope");
    invalid = graph;
    invalid.nodes[3].inputs[0] = 5;
    if (invalid.order()) return fail("Accepted recursive visual call");
    invalid = graph;
    invalid.nodes[5].inputs[0] = 1;
    if (invalid.order()) return fail("Accepted scalar as a function");
    invalid = graph;
    invalid.erase(6);
    if (!invalid.order() || invalid.nodes.back().inputs[1] != -1)
        return fail("Optional write guard left a dangling reference");

    auto recorder = std::make_shared<Trace::Recorder>();
    Debugger debug;
    debug.trace(recorder);
    auto text = Program::signature(graph, "Pulse");
    std::uint64_t key{};
    if (!text || std::from_chars(text->data(), text->data() + text->size(), key, 16).ec != std::errc{})
        return fail("Missing graph signature");
    recorder->arm(key, 2);
    if (recorder->begin(key, 1) || recorder->begin(key ^ 1, 2)) return fail("Trace mixed actors or graphs");
    for (int i = 0; i < 18; ++i) {
        auto* frame = recorder->begin(key, 2);
        if (!frame || frame->hit(63) || frame->hit(255)) return fail("Trace reused stale node values");
        frame->record(63, i);
        frame->record(255, 2 * i);
        frame->record(256, 0);
        if (!frame->hit(255) || frame->values[255] != 2 * i || frame->hit(127) || frame->hit(256))
            return fail("Invalid large graph trace");
    }
    recorder->stop();
    debug.identify("Pulse.ecs.json", graph);
    auto* sample = debug.sample(false);
    if (!sample || !sample->hit(63) || sample->values[63] != 17 || debug.sample(true) || recorder->size(key) != 16 ||
        recorder->recent(key, 16) || recorder->begin(key, 2))
        return fail("Incorrect graph debug history");
    recorder->arm(key, 2, Trace::Break::Nonzero, 255);
    auto* capture = recorder->begin(key, 2);
    if (!capture) return fail("Missing capture");
    recorder->mark(*capture, 255, 0, 4);
    recorder->mark(*capture, 62, 1, 9);
    if (recorder->takePause()) return fail("Graph stopped on the wrong node or value");
    recorder->mark(*capture, 255, 8, 7);
    recorder->mark(*capture, 255, 9, 2);
    if (recorder->recording(key) || recorder->begin(key, 2) || !recorder->takePause() ||
        recorder->takePause() || capture->breakNode != 255 || capture->breakValue != 8 ||
        capture->count != 3 || capture->steps[0].value != 0 || capture->steps[1].nanoseconds != 9 ||
        capture->steps[2].node != 255 || capture->values[255] != 8)
        return fail("Lost first hit or paused the graph more than once");
    recorder->arm(key, -1, Trace::Break::Zero, 12);
    capture = recorder->begin(key, 4);
    if (!capture || capture->count || capture->breakNode >= 0) return fail("Stale graph breakpoint");
    for (unsigned n = 0; n < Trace::nodeLimit + 3; ++n) recorder->mark(*capture, 12, n + 1, 1);
    recorder->mark(*capture, 12, 0, 3);
    if (!recorder->takePause() || capture->count != Trace::nodeLimit || capture->omitted != 4 ||
        capture->breakNode != 12 || capture->values[12] != 0) return fail("Trace overflow lost breakpoint");
    debug.identify("Pulse.ecs.json", graph);
    if (debug.takeFocus() != 12 || debug.takeFocus() >= 0) return fail("Missing graph focus after break");
    graph.nodes[5].number = 2;
    debug.identify("Pulse.ecs.json", graph);
    if (debug.sample(false)) return fail("Trace of an older graph displayed on edited graph");
    return {};
}
} // namespace Editor
