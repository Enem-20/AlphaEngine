#pragma once
#include "BehaviorCatalog.hpp"
#include "GraphWiring.hpp"

namespace Editor::Behavior {
// Paint, hit testing, cable endpoints and marquee selection use the same
// rectangles, including the actual arity of a chosen C++/Lua function.
struct CanvasLayout {
    static constexpr int width = 248;
    struct Item {
        Box body;
        const Signature* signature;
        int pins;
        bool outputEnabled;
        Box title() const { return {body.x, body.y, width, 26}; }
        Box input(int pin) const { return {body.x - 7, body.y + 33 + pin * 22, 16, 16}; }
        Box output() const { return {body.x + width - 9, body.y + 33, 16, 16}; }
        Box number(Op op) const { return {body.x, body.y + 28 + (op == Repeat ? 44 : 0), width - 10, 28}; }
    };
    std::array<Item, Graph::limit> items;
    explicit CanvasLayout(const Graph& graph, const Catalog& catalog) {
        for (int i = 0; i < int(graph.nodes.size()); ++i) {
            const auto& n = graph.nodes[i];
            auto* sig = external(n.op) ? catalog.find(n.op, n.field) : nullptr;
            const int pins = external(n.op) ? (sig ? int(std::min(sig->args.size(), n.inputs.size())) : 0)
                                            : ops[n.op].pins;
            const int rows = std::max(1, pins) + int(n.op == Repeat);
            items[i] = {{n.x, n.y, width, 60 + (rows - 1) * 22}, sig, pins, !writes(n.op)};
        }
    }
    static std::array<Box, 3> segments(Box a, Box b) {
        const int x1 = a.x + 8, y1 = a.y + 8, x2 = b.x + 8, y2 = b.y + 8, mid = (x1 + x2) / 2;
        return {Box{std::min(x1, mid), y1, std::abs(mid - x1) + 2, 2},
                Box{mid, std::min(y1, y2), 2, std::abs(y2 - y1) + 2},
                Box{std::min(mid, x2), y2, std::abs(x2 - mid) + 2, 2}};
    }
    void cables(const Graph& graph, auto visit) const {
        for (int i = 0; i < int(graph.nodes.size()); ++i)
            for (int p = 0; p < items[i].pins; ++p) {
                const int source = graph.nodes[i].inputs[p];
                if (source >= 0) visit(GraphPin{i, p}, items[source].output(), items[i].input(p));
            }
    }
    struct Hit {
        int node{-1};
        GraphPin pin{};
        bool cable{}, moveSource{};
    };
    Hit hit(const Graph& graph, float x, float y) const {
        for (int i = int(graph.nodes.size()) - 1; i >= 0; --i) {
            const auto& item = items[i];
            if (item.outputEnabled && item.output().contains(x, y)) return {i, {i}};
            for (int p = 0; p < item.pins; ++p)
                if (item.input(p).contains(x, y)) return {i, {i, p}};
            if (item.body.contains(x, y)) return {i};
        }
        Hit result;
        cables(graph, [&](GraphPin pin, Box a, Box b) {
            for (auto line : segments(a, b)) {
                if (!Box{line.x - 3, line.y - 3, line.w + 6, line.h + 6}.contains(x, y)) continue;
                result = {pin.node, pin, true, closerToSource(x, y, a, b)};
                break;
            }
        });
        return result;
    }
};
} // namespace Editor::Behavior
