#pragma once
#include "ShaderDocument.hpp"

namespace Editor::Shaders {
// The editor only resolves sources and chooses an output target. All graph semantics live in the SDK.
class Session {
    Library library_;
public:
    bool changed(const Storage& files) { return library_.changed(files); }
    void reset() { library_={}; }
    Result<Graph> material(const Storage& files,const Graph& source,Text name,bool compact) {
        auto compiled=library_.resolve(files,source,name);
        if (!compiled || !compact) return compiled;
        auto order=compiled->order(compiled->first(Op::Material)->id);
        if (!order) return fail(order.error());
        return Fallback::bake(*compiled,*order).preview();
    }
    static Status syntax(Text expression) {
        Graph scratch;
        int a=scratch.add(Op::Color,0,0);
        int b=scratch.add(Op::Color,0,0);
        int p=scratch.add(Op::Parameter,0,0);
        auto result=Expression(scratch,expression,{a,b},p).compile();
        return result ? Status{} : Status(fail(result.error()));
    }
};
}
