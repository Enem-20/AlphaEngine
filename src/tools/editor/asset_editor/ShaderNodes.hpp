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

    bool available(const Graph& graph, GraphPin fixed) const {
        const auto* node = graph.get(fixed.node);
        if (!node || !graph.canAdd(op) || terminal(op)) return false;
        if (fixed.input())
            return port == -1 && compatible(op, node->op, fixed.port) && !node->inputs[fixed.port];
        return compatible(node->op, op, port);
    }

    Text inputName() const {
        const auto& ports = spec(op).ports;
        return port >= 0 && !ports[1].empty() ? ports[port] : Text{};
    }

    static void choices(const Graph& graph, GraphPin fixed, auto offer) {
        const auto* node = graph.get(fixed.node);
        if (!node || graph.nodes.size() >= Graph::limit) return;
        for (auto group : nodeGroups(render(node->op))) group.each([&](Op op) {
            const int end = fixed.input() ? 0 : int(spec(op).ports.size());
            for (int i = fixed.input() ? -1 : 0; i < end; ++i) {
                WireNode candidate{op, i};
                if (candidate.available(graph, fixed)) offer(candidate);
            }
        });
    }

    int insert(Graph& graph, GraphPin fixed, int x, int y) const {
        if (!available(graph, fixed)) return 0;
        const int id = graph.add(op, x, y);
        if (!id) return 0;
        auto status = fixed.input() ? graph.link(id, fixed.node, fixed.port) : graph.link(fixed.node, id, port);
        if (status) return id;
        graph.remove(id);
        return 0;
    }
};
}
