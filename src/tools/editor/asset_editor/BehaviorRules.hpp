#pragma once
#include "BehaviorCatalog.hpp"
#include <optional>

namespace Editor::Behavior {
struct WidgetAddress {
    std::string_view screen, key;
    static std::optional<WidgetAddress> parse(std::string_view value) {
        const auto at = value.find('#');
        if (!at || at == value.npos || at + 1 == value.size() || value.size() > 128 ||
            value.find('#', at + 1) != value.npos ||
            value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789#-_.:/") !=
                value.npos) return {};
        return WidgetAddress{value.substr(0, at), value.substr(at + 1)};
    }
};

// Local and indexed writes share the same component field. A variable is a
// separate destination even when it is read by several nodes.
inline bool destinationFree(const Graph& graph, Op op, std::string_view field, const Node* editing = nullptr) {
    if (op != Store && op != Write && op != OtherWrite) return true;
    return std::ranges::none_of(graph.nodes, [&](const Node& n) {
        return &n != editing && (op == Store ? n.op == Store : n.op == Write || n.op == OtherWrite) &&
               n.field == field;
    });
}
inline std::string variableName(const Graph& graph, Op op, Kind type) {
    std::string name = "Value";
    auto conflicts = [&](const Node& other) {
        return variable(other.op) && other.field == name && other.kind != type;
    };
    for (int suffix = 2; !destinationFree(graph, op, name) || std::ranges::any_of(graph.nodes, conflicts); ++suffix)
        name = "Value" + std::to_string(suffix);
    return name;
}
inline constexpr auto libraryCallError = "Reusable subgraphs call float functions";
inline constexpr auto nestedCallError = "Keep lookups and nested calls outside the function body";
inline bool allowedCall(const Signature& sig, bool library) {
    return !sig.ambiguous && (!library || sig.numeric());
}
inline bool libraryNode(const Node& node, const Catalog& catalog) {
    if (!reusable(node.op)) return false;
    if (!external(node.op)) return true;
    const auto* sig = catalog.find(node.op, node.field);
    return sig && allowedCall(*sig, true);
}
inline bool canPlace(const Graph& graph, Op op, const Catalog& catalog) {
    if (graph.nodes.size() >= Graph::limit) return false;
    if (op == ReturnValue)
        return std::ranges::all_of(graph.nodes, [&](const Node& n) {
            return n.op != ReturnValue && libraryNode(n, catalog);
        });
    return reusable(op) || !graph.library();
}

// In a library, every declared call port must be float. Regular int-to-float
// coercion is still valid for an Integer feeding a float parameter.
inline bool invalidLibraryPort(const Node& source, const Node& target, int pin, const Catalog& catalog) {
    if (external(source.op)) {
        auto* sig = catalog.find(source.op, source.field);
        if (!sig || sig->output != Kind::Number) return true;
    }
    return external(target.op) && inputKind(target, pin, catalog) != Kind::Number;
}
inline bool invalidCallWire(const Graph& graph, bool library, const Bindings& fields, const Catalog& catalog,
                            const Node& target, int pin) {
    const int id = target.inputs[pin];
    if (id < 0) return false;
    const Node& source = graph.nodes[id];
    if (!external(source.op) && !external(target.op)) return false;
    return !accepts(target, pin, resultKind(source, fields, catalog), catalog) ||
           (library && invalidLibraryPort(source, target, pin, catalog));
}

// Both compilation and editing use this rule. An incomplete expression may
// still acquire an Argument through an unconnected input.
inline const char* scopeError(Op op, bool local, bool complete = true) {
    if (op == Function) return !local && complete ? "Connect an expression using Argument to Function" : nullptr;
    if (!local) return nullptr;
    if (writes(op)) return "Use Argument inside a Function, then connect Call or Repeat to Write";
    if (peer(op) || op == Call || op == Repeat || external(op)) return nestedCallError;
    return nullptr;
}

// Evaluate a single proposed edge without editing the draft. Only the target
// and its consumers are checked, so unrelated incomplete nodes remain editable.
class WireScope {
    struct State { bool local{}, open{}, affected{}, localCall{}; };
    const Graph& graph;
    const Catalog& catalog;
    const Node& source;
    const Node& target;
    int port;
    std::array<std::optional<State>, Graph::limit> seen{};
    const char* error{};

    State existing(int i) {
        if (!seen[i]) {
            seen[i] = State{.open = true}; // also bound traversal of malformed cyclic drafts
            seen[i] = visit(graph.nodes[i]);
        }
        return *seen[i];
    }
    State visit(const Node& n) {
        State state{n.op == Argument, false, &n == &target};
        auto* sig = external(n.op) ? catalog.find(n.op, n.field) : nullptr;
        const int count = inputCount(n, sig);
        for (int p = 0; p < count; ++p) {
            State input;
            if (&n == &target && p == port) input = visit(source);
            else if (n.inputs[p] >= 0) input = existing(n.inputs[p]);
            else input.open = external(n.op) || !optionalPin(n.op, p);
            state.local |= input.local;
            state.open |= input.open;
            state.affected |= input.affected;
            state.localCall |= input.localCall;
        }
        state.localCall |= state.local && external(n.op);
        if (state.affected && !error)
            error = state.localCall ? nestedCallError : scopeError(n.op, state.local, !state.open);
        return n.op == Function ? State{} : state;
    }
  public:
    WireScope(const Graph& g, const Catalog& c, const Node& from, const Node& to, int p)
        : graph(g), catalog(c), source(from), target(to), port(p) {}
    const char* check(bool inserting = false) {
        if (target.op == ReturnValue || graph.library())
            return invalidLibraryPort(source, target, port, catalog) ? libraryCallError : nullptr;
        visit(target);
        if (!error && std::ranges::any_of(graph.nodes, [&](const Node& n) { return &n == &target; }))
            for (int i = 0; i < int(graph.nodes.size()) && !error; ++i) existing(i);
        // The user can wire Argument through a pure external call before
        // placing Return. Both endpoints, including a prospective new node,
        // must be legal in that subgraph and leave room for its Return.
        if (error && graph.nodes.size() + unsigned(inserting) < Graph::limit &&
            libraryNode(source, catalog) && libraryNode(target, catalog) &&
            canPlace(graph, ReturnValue, catalog)) return nullptr;
        return error;
    }
};
} // namespace Editor::Behavior
