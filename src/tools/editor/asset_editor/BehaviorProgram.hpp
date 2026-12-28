#pragma once
#include "BehaviorModel.hpp"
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
    std::set<std::string> headers, actors;
    std::array<std::uint64_t, Graph::limit> closure{};
    std::uint64_t locals{};
    bool peers{};

    static constexpr auto bit(int i) { return std::uint64_t(1) << i; }
    static Result<std::string> signature(const Graph& g, const std::string& name) {
        auto encoded = g.encode();
        if (!encoded) return fail(encoded.error());
        return AssetFingerprint::hash(name + *encoded);
    }
    static Result<Program> compile(const Graph& g, const Bindings& fields, const std::string& name) {
        if (!identifier(name)) return fail("Use a C++ identifier for the graph filename");
        auto order = g.order();
        if (!order) return fail(order.error());
        Program p{g, fields, name, std::move(*order)};
        std::set<std::string> destinations;
        for (int i : p.order) {
            const Node& n = g.nodes[i];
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
                if (peer(n.op) || n.op == Call || n.op == Repeat)
                    return fail("Keep lookups and nested calls outside the function body");
                p.locals |= bit(i);
            }
            p.closure[i] |= bit(i);
        }
        if (p.actors.empty()) return fail("Add a local Read or Write to select actors for this graph");
        return p;
    }
};
} // namespace Editor::Behavior
