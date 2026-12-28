#pragma once
#include <Alpha/Engine/Authoring/ShaderGraph.hpp>

namespace Alpha::Engine::Authoring::Shaders {

// Evaluate the component-wise part of the graph for CPU preview and fixed-function export.
inline Vector arithmetic(Op op,Vector a,Vector b,Vector p) {
    if (op==Op::Color || op==Op::Parameter || op==Op::Literal) return p;
    if (op==Op::Dot) {
        float sum=0;
        for (unsigned i=0;i<4;++i) sum+=a[i]*b[i];
        return {sum,sum,sum,sum};
    }
    for (unsigned i=0;i<4;++i) {
        auto& x=a[i];
        const auto y=b[i];
        switch (op) {
        case Op::Add: x+=y; break;
        case Op::Subtract: x-=y; break;
        case Op::Multiply: x*=y; break;
        case Op::Divide: x=y==0 ? 0 : x/std::copysign(std::max(std::abs(y),.00001f),y); break;
        case Op::Minimum: x=std::min(x,y); break;
        case Op::Maximum: x=std::max(x,y); break;
        case Op::Absolute: x=std::abs(x); break;
        case Op::Sine: x=std::sin(x); break;
        case Op::Cosine: x=std::cos(x); break;
        case Op::Fraction: x-=std::floor(x); break;
        case Op::Root: x=std::sqrt(std::max(x,0.f)); break;
        case Op::Power: x=std::pow(std::clamp(std::abs(x),.00001f,100.f),std::clamp(y,-4.f,4.f)); break;
        case Op::Invert: if (i!=3) x=1-x; break;
        case Op::Clamp: x=std::clamp(x,0.f,1.f); break;
        case Op::Blend: x=std::lerp(x,y,p[0]); break;
        default: return a;
        }
    }
    return a;
}

// Bake a representative RGBA multiplier while preserving the albedo lookup.
// View-dependent lighting and screen passes don't exist on a fixed-function target.
struct Fallback {
    Vector color{1,1,1,1};
    std::string texture;
    static Fallback bake(const Graph& graph,const Graph::Order& order) {
        Fallback result;
        std::array<Vector,Graph::limit+1> values{};
        for (auto id : order) {
            auto& node=*graph.get(id);
            auto a=values[node.inputs[0]],b=values[node.inputs[1]];
            auto& out=values[id];
            switch (node.op) {
            case Op::Texture:
                result.texture=graph.texture;
                out={1,1,1,1};
                break;
            case Op::Tint: out={1,1,1,1}; break;
            case Op::UV: out={.5f,.5f,0,1}; break;
            case Op::Normal: out={.5f,.5f,1,1}; break;
            case Op::Checker: out=arithmetic(Op::Blend,a,b,{.5f}); break;
            case Op::Material:
                for (unsigned i=0;i<4;++i) result.color[i]=std::isfinite(a[i]) ? std::clamp(a[i],0.f,1.f) : 0.f;
                break;
            default: out=arithmetic(node.op,a,b,node.values); break;
            }
        }
        return result;
    }
    Graph preview() const {
        auto graph=Graph::preset(false);
        graph.get(graph.first(Op::Color)->id)->values=color;
        if (!texture.empty()) {
            graph.texture=texture;
            graph.get(graph.first(Op::Tint)->id)->op=Op::Texture;
        }
        return graph;
    }
};
}
