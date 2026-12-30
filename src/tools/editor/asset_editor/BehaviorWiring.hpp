#pragma once
#include "BehaviorRules.hpp"
#include "GraphWiring.hpp"

namespace Editor::Behavior {
// Build the choices only on a drop. Each entry owns its title for as long as
// the popup is open and describes the exact node and pin that were checked.
struct WireInsertion {
    struct Option {
        Node node;
        int pin;
        std::string title;
    };
    GraphPin fixed;
    std::vector<Option> options;

    WireInsertion(GraphPin port, const Graph& graph, const Bindings& fields, const Catalog& catalog,
                  const std::string& graphName) : fixed(port) {
        if (graph.nodes.size() >= Graph::limit) return;
        const auto& endpoint = graph.nodes[port.node];
        const Kind type = port.output() ? resultKind(endpoint, fields, catalog)
                                        : inputKind(endpoint, port.port, catalog);
        if (type == Kind::None) return;
        const bool library = graph.library();
        auto offer = [&](const Node& node, const Signature* sig = nullptr) {
            auto title = [&] {
                std::string name = ops[node.op].title;
                if (!node.field.empty()) name += "  " + node.field;
                return name;
            };
            if (port.input()) {
                if (accepts(endpoint, port.port, resultKind(node, fields, catalog), catalog) &&
                    !WireScope(graph, catalog, node, endpoint, port.port).check(true))
                    options.push_back({node, -1, title()});
                return;
            }
            const int pins = inputCount(node, sig);
            for (int p = 0; p < pins; ++p) {
                if (!accepts(node, p, type, catalog) || WireScope(graph, catalog, endpoint, node, p).check(true)) continue;
                auto label = title();
                if (pins > 1) {
                    label += " / ";
                    label += sig ? sig->args[p].second : ops[node.op].labels[p];
                }
                options.push_back({node, p, std::move(label)});
            }
        };
        for (int i = 0; i < Count; ++i) {
            const Op op = Op(i);
            if ((port.input() && writes(op)) || (port.output() && !ops[op].pins)) continue;
            if (!canPlace(graph, op, catalog)) continue;
            Node node{op};
            if (external(op)) {
                for (const auto& [key, sig] : catalog.functions) {
                    if (key.first != op || !allowedCall(sig, library)) continue;
                    if (op == Subgraph) {
                        std::set<std::string> visited;
                        if (catalog.recursive(key.second, graphName, visited)) continue;
                    }
                    node.field = key.second;
                    offer(node, &sig);
                }
            } else if (usesField(op)) {
                // One entry per operation, preselecting a compatible field.
                // A float at the top of the list must not hide an int below.
                const auto before = options.size();
                for (const auto& field : fields) {
                    if (!destinationFree(graph, op, field.first)) continue;
                    node.field = field.first;
                    offer(node);
                    if (before != options.size() || port.output() || op == HasField || type != Kind::Integer) break;
                }
            } else {
                if (variable(op)) {
                    if (type == Kind::Function) continue;
                    node.kind = type;
                    node.field = variableName(graph, op, type);
                }
                offer(node);
            }
        }
    }
};
} // namespace Editor::Behavior
