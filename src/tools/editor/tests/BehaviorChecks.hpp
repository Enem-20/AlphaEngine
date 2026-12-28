#pragma once
#include "BehaviorDebugger.hpp"
#include "BehaviorGraph.hpp"

namespace Editor {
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
        !code->contains("trace.mark(12, v12)"))
        return fail("Invalid graph event, function, loop or actor code");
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
        if (!frame || frame->hit(63)) return fail("Trace reused stale node values");
        frame->active = std::uint64_t(1) << 63;
        frame->values[63] = i;
    }
    recorder->stop();
    debug.identify("Pulse.ecs.json", graph);
    auto* sample = debug.sample(false);
    if (!sample || !sample->hit(63) || sample->values[63] != 17 || debug.sample(true) || recorder->size(key) != 16 ||
        recorder->recent(key, 16) || recorder->begin(key, 2))
        return fail("Incorrect graph debug history");
    graph.nodes[5].number = 2;
    debug.identify("Pulse.ecs.json", graph);
    if (debug.sample(false)) return fail("Trace of an older graph displayed on edited graph");
    return {};
}
} // namespace Editor
