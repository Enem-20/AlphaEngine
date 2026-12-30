#pragma once
#include "ShaderGraph.hpp"
#include "GraphWiring.hpp"

namespace Editor::Shaders {
// The palette, context menu and wire suggestions share the list of
// authorable nodes. Internal expression instructions have no palette entry.
struct NodeGroup {
    Text title;
    Op first, last;
    int size() const { return int(last) - int(first) + 1; }
    void each(auto visit) const {
        for (int i = int(first); i <= int(last); ++i) visit(Op(i));
    }
};

inline std::span<const NodeGroup> nodeGroups(bool passes) {
    static constexpr NodeGroup surface[]{
        {"Add input", Op::Color, Op::Checker},
        {"Add operation", Op::Add, Op::Fresnel},
        {"Add shader", Op::PBR, Op::Shadow},
        {"Add expression or graph", Op::Custom, Op::InputB}
    };
    static constexpr NodeGroup renderPasses[]{{"Add pass", Op::Depth, Op::Occlusion}};
    if (passes) return renderPasses;
    return surface;
}

struct WireNode {
    Op op;
    int port; // Input on the new node, or -1 when it supplies the output.

    static void choices(const Graph& graph, GraphPin fixed, auto offer) {
        const auto* node = graph.get(fixed.node);
        if (!node || graph.nodes.size() >= Graph::limit) return;
        if (fixed.input() && (unsigned(fixed.port) >= node->inputs.size() || node->inputs[fixed.port])) return;
        for (auto group : nodeGroups(render(node->op))) group.each([&](Op op) {
            if (!graph.canAdd(op)) return;
            if (fixed.input()) {
                if (compatible(op, node->op, fixed.port)) offer(WireNode{op, -1});
            } else {
                for (int i = 0; i < int(spec(op).ports.size()); ++i)
                    if (compatible(node->op, op, i)) offer(WireNode{op, i});
            }
        });
    }

    int insert(Graph& graph, GraphPin fixed, int x, int y) const {
        const auto* node = graph.get(fixed.node);
        if (!node) return 0;
        if (fixed.input()) {
            if (!compatible(op, node->op, fixed.port) || node->inputs[fixed.port]) return 0;
        } else if (!compatible(node->op, op, port)) return 0;
        const int id = graph.add(op, x, y);
        if (!id) return 0;
        auto status = fixed.input() ? graph.link(id, fixed.node, fixed.port) : graph.link(fixed.node, id, port);
        if (status) return id;
        graph.remove(id);
        return 0;
    }
};
}
