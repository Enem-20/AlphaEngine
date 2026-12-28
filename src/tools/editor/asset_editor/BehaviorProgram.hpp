#pragma once
#include "BehaviorCatalog.hpp"
#include <set>

namespace Editor::Behavior {
// Every expression is evaluated in the outer scope unless it depends on
// Argument. A function captures the outer values and gets its own locals for
// those expressions.
struct Program {
    const Graph& graph;
    const Bindings& fields;
    std::string name;
    std::vector<int> order;
    const Catalog& catalog;
    std::set<std::string> headers, actors;
    std::set<std::string> sdkActors;
    std::map<std::string, Kind> variables;
    std::map<std::string, unsigned> scripts;
    bool library{}, needsScene{};
    std::array<std::uint64_t, Graph::limit> closure{};
    std::uint64_t locals{};
    bool peers{};

    static constexpr auto bit(int i) { return std::uint64_t(1) << i; }
    static Result<std::string> signature(const Graph& g, const std::string& name) {
        auto encoded = g.encode();
        if (!encoded) return fail(encoded.error());
        return AssetFingerprint::hash(name + *encoded);
    }
    Status validate(const Node& n, int i) {
        needsScene |= n.op == Visible || n.op == Progress || n.op == SceneSize;
        auto problem = [&](const std::string& message) -> Status {
            return fail("Node " + std::to_string(i + 1) + " " + ops[n.op].title + " - " + message);
        };
        if (library && (usesField(n.op) || variable(n.op) || action(n.op) || n.op == Script || n.op == OnStart ||
                        n.op == Every || n.op == Seconds || n.op == Index || n.op == SceneSize || n.op == Call ||
                        n.op == Repeat || n.op == Function))
            return problem("Keep a subgraph independent of scene state");
        if (n.op == Integer && (std::trunc(n.number) != n.number || std::abs(n.number) > 16777216.f))
            return problem("Use an integer between -16777216 and 16777216");
        if (variable(n.op)) {
            if (!identifier(n.field) || n.field.size() > 48) return problem("Choose a valid variable name");
            auto [pos, added] = variables.emplace(n.field, n.kind);
            if (!added && pos->second != n.kind) return problem("Variable has conflicting types");
        }
        if (external(n.op)) {
            auto* sig = catalog.find(n.op, n.field);
            if (!sig || !identifier(n.field)) return problem("Select a unique exported function");
            if (library && !sig->numeric()) return problem("Reusable subgraphs call float functions");
            if (n.op == Subgraph) {
                std::set<std::string> visited;
                if (catalog.recursive(n.field, name, visited)) return problem("Recursive or missing subgraph");
                headers.emplace(sig->file);
            } else {
                headers.emplace("Alpha/Engine/BehaviorCall.hpp");
                if (n.op == Native)
                    headers.emplace("../graphs/" + sig->file);
                else {
                    scripts.emplace(sig->file, unsigned(scripts.size()));
                    headers.emplace("Alpha/Engine/GameLua.hpp");
                }
            }
            for (int j = 0; j < 3; ++j)
                if ((unsigned(j) < sig->args.size()) != (n.inputs[j] >= 0))
                    return problem("Connect exactly " + std::to_string(sig->args.size()) + " arguments");
        }
        if (n.op == Visible || n.op == Progress) {
            auto hash = n.field.find('#');
            if (hash == std::string::npos || hash == 0 || hash + 1 >= n.field.size() || n.field.size() > 128 ||
                n.field.find('#', hash + 1) != n.field.npos ||
                n.field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789#-_.:/") !=
                    n.field.npos)
                return problem("Enter screen#widget");
            headers.emplace("Alpha/Engine/UI.hpp");
        }
        if (n.op == Velocity2D || n.op == Velocity3D) {
            sdkActors.emplace(n.op == Velocity2D ? "Physics::RigidBody2D" : "Physics::RigidBody3D");
            headers.emplace("Alpha/Engine/RigidBody.hpp");
        }
        if (n.op == Sound) {
            sdkActors.emplace("AudioSource");
            headers.emplace("Alpha/Engine/AudioScene.hpp");
        }
        if (n.op == Animate) {
            sdkActors.emplace("Animator");
            headers.emplace("Alpha/Engine/Animator.hpp");
        }
        for (int pin = 0; pin < 3; ++pin)
            if (n.inputs[pin] >= 0) {
                auto supplied = resultKind(graph.nodes[n.inputs[pin]], fields, catalog);
                if (!accepts(n, pin, supplied, catalog))
                    return problem("Input " + std::to_string(pin + 1) + " expects " +
                                   typeName(inputKind(n, pin, catalog)) + ", got " + typeName(supplied));
            }
        return {};
    }
    static Result<Program> compile(const Graph& g, const Bindings& fields, const std::string& name,
                                   const Catalog& catalog) {
        if (!identifier(name)) return fail("Use a C++ identifier for the graph filename");
        auto order = g.order();
        if (!order) return fail(order.error());
        Program p{g, fields, name, std::move(*order), catalog};
        p.library = g.library();
        if (p.library && std::ranges::count(g.nodes, ReturnValue, &Node::op) != 1) return fail("Use a single Return");
        std::set<std::string> destinations;
        for (int i : p.order) {
            const Node& n = g.nodes[i];
            if (auto s = p.validate(n, i); !s) return fail(s.error());
            if (n.op == Store && !destinations.insert(n.field).second) return fail("Use one Set var per variable");
            if (p.library) continue;
            if (usesField(n.op)) {
                auto key = fields.find(n.field);
                if (key == fields.end()) return fail("Select an available numeric field for " + n.field);
                const auto& binding = key->second;
                if (writes(n.op) && !destinations.insert(n.field).second)
                    return fail("Use one Write per field. Combine alternatives with Select");
                p.headers.emplace(binding.header);
                if (peer(n.op)) {
                    const int source = n.inputs[n.op == OtherWrite ? 1 : 0];
                    p.peers |= g.nodes[source].op != Index;
                } else
                    p.actors.emplace(binding.type);
            }
            for (int link : n.inputs)
                if (link >= 0 && g.nodes[link].op != Function) p.closure[i] |= p.closure[link];
            bool local = (p.closure[i] & p.locals) != 0 || n.op == Argument;
            if (n.op == Function) {
                if (!local) return fail("Connect an expression using Argument to Function");
                // Do not propagate local variables to callers.
                continue;
            }
            if (local) {
                if (writes(n.op))
                    return fail("Use Argument inside a Function, then connect Call or "
                                "Repeat to Write");
                if (peer(n.op) || n.op == Call || n.op == Repeat || external(n.op))
                    return fail("Keep lookups and nested calls outside the function body");
                p.locals |= bit(i);
            }
            p.closure[i] |= bit(i);
        }
        if (!p.library && p.actors.empty() && p.sdkActors.empty())
            for (auto& node : g.nodes)
                if (peer(node.op) || node.op == Index)
                    return fail("Add a local Read or Write to select actors for this graph");
        return p;
    }
};
} // namespace Editor::Behavior
