#pragma once
#include <Alpha/Engine/Authoring/ShaderExpression.hpp>

namespace Alpha::Engine::Authoring::Shaders {

// Inline only the material branch of a referenced graph. The outer graph owns the render passes.
// The loader is supplied by the caller (asset store, open editor documents, or an in-memory test).
class Subgraphs {
    Graph flat_;
    std::vector<std::string> stack_;
    unsigned count_{};
    using Inputs = std::array<int,2>;

    static bool merge(std::string& slot,const std::string& resource) {
        if (slot.empty()) slot=resource;
        return resource.empty() || slot==resource;
    }
    Result<int> expand(const Graph& graph,Inputs ports,bool root,auto& load) {
        if (auto s=graph.validate(); !s) return fail(s.error());
        const int output=graph.first(Op::Material)->id;
        auto order=graph.order(output);
        if (!order) return fail(order.error());
        std::array<int,Graph::limit+1> mapped{};
        for (int id : *order) {
            const auto& n=*graph.get(id);
            const Inputs wires{mapped[n.inputs[0]],mapped[n.inputs[1]]};
            if (n.op==Op::Material) {
                if (root) flat_.get(id)->inputs=wires;
                return wires[0];
            }
            if (n.op==Op::Subgraph) {
                if (!Graph::validName(n.reference)) return fail("Select a graph for Subgraph "+std::to_string(id));
                if (std::ranges::contains(stack_,n.reference)) return fail("Recursive subgraph "+n.reference);
                if (stack_.size()>=9 || ++count_>64) return fail("Subgraphs exceed 8 levels or 64 calls");
                auto nested=load(n.reference);
                if (!nested) return fail(n.reference+": "+nested.error());
                stack_.push_back(n.reference);
                auto value=expand(*nested,wires,false,load);
                stack_.pop_back();
                if (!value) return fail(n.reference+": "+value.error());
                mapped[id]=*value;
                continue;
            }
            if (!root && n.op==Op::Texture && !merge(flat_.texture,graph.texture))
                return fail("Subgraph must use the same albedo texture as its parent");
            if (!root && n.op==Op::PBR)
                for (unsigned i=0;i<Graph::MapCount;++i)
                    if (!merge(flat_.maps[i],graph.maps[i])) return fail("Conflicting subgraph PBR maps");
            bool input=n.op==Op::InputA || n.op==Op::InputB;
            if (input && ports[n.op==Op::InputB]) {
                mapped[id]=ports[n.op==Op::InputB];
                continue;
            }
            auto operation=input ? Op::Color : n.op==Op::Custom ? Op::Parameter : n.op;
            int dest=root ? id : flat_.add(operation,0,0);
            if (!dest) return fail("Expanded graph exceeds the 64-node budget");
            auto& result=*flat_.get(dest);
            result.op=operation;
            result.values=n.values;
            result.inputs=n.op==Op::Custom ? Inputs{} : wires;
            result.expression.clear();
            mapped[id]=dest;
            if (n.op==Op::Custom) {
                auto value=Expression(flat_,n.expression,wires,dest).compile();
                if (!value) return fail("Expression "+std::to_string(id)+": "+value.error());
                mapped[id]=*value;
            }
        }
        return fail("Missing material output");
    }
public:
    static Result<Graph> resolve(const Graph& source,Text name,auto&& load) {
        Subgraphs builder;
        builder.flat_=source;
        builder.flat_.nodes.reserve(Graph::limit);
        builder.stack_.emplace_back(name);
        auto value=builder.expand(source,{},true,load);
        if (!value) return fail(value.error());
        auto& graph=builder.flat_;
        auto used=graph.order(graph.first(Op::Material)->id);
        if (!used) return fail(used.error());
        std::erase_if(graph.nodes,[&](const Node& n){
            return !render(n.op) && !std::ranges::contains(*used,n.id);
        });
        if (auto s=graph.validate(); !s) return fail(s.error());
        return std::move(graph);
    }
    static Result<Graph> resolve(const Graph& source) {
        return resolve(source,"",[](const std::string&)->Result<Graph>{
            return fail("Supply a graph library to resolve this reference");
        });
    }
};
}
