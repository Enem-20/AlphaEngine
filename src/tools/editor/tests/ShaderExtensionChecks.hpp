#pragma once
#include "ShaderSession.hpp"
#include "ShaderGpuPreview.hpp"
#include "ShaderPreview.hpp"

namespace Editor::Shaders {
inline Status checkShaderExtensions(const Storage& files,const Path& root) {
    using Alpha::Engine::readDocumentFile;
    if (!Session::syntax("saturate(A * P + B * 0.2)") ||
        !Session::syntax("sqrt(abs(sin(uv.x * pi)))") || Session::syntax("A +") ||
        Session::syntax("P; import x") || Session::syntax("A.xy") ||
        Session::syntax("pow(A)") || Session::syntax(std::string(256,'-')+"1"))
        return fail("Custom shader syntax or nesting validation failed");
    Document child;
    child.graph=Graph::function();
    auto* fn=child.graph.get(child.graph.first(Op::Custom)->id);
    fn->label="Color mix";
    fn->expression="saturate(lerp(A, B, P.x))";
    fn->values[0]=.25f;
    if (auto s=files.save(child,"ColorMix"); !s) return s;
    auto roundtrip=files.open(files.source("ColorMix"));
    if (!roundtrip || roundtrip->graph!=child.graph) return fail("Custom shader node lost during save");
    Document parent;
    parent.graph=Graph::preset(false);
    auto& g=parent.graph;
    int a=g.first(Op::Color)->id,b=g.first(Op::Tint)->id;
    g.get(a)->values={1,0,0,1};
    g.get(b)->op=Op::Color;
    g.get(b)->values={0,0,1,1};
    auto mix=g.add(Op::Subgraph,350,150,a,b);
    g.get(mix)->reference="ColorMix";
    if (!g.link(mix,g.first(Op::Material)->id,0)) return fail("Cannot connect subgraph");
    Session session;
    auto plan=session.material(files,g,"Composed",false);
    if (!plan || plan->needsExpansion() || !PreviewProgram::build(*plan,true,false))
        return fail("Subgraph expansion or GPU preview failed");
    Preview preview;
    if (!preview.update(*plan,true,false)) return fail("CPU subgraph preview failed");
    auto pixels=preview.rgba;
    if (auto s=files.save(parent,"Composed"); !s) return s;
    auto material=root/"assets/materials/Composed.mat";
    auto paired=files.fromMaterial(material);
    if (!paired || paired->graph!=g) return fail("Cannot return to a graph from the material editor");
    auto fallback=readDocumentFile(root/"assets/materials/Composed.mat.ps1.json");
    if (!fallback || fallback->contains("shader") || fallback->contains("parameter") ||
        !fallback->contains("0.75") || !fallback->contains("0.25"))
        return fail("PS1 material did not bake subgraph blend");
    auto baked=session.material(files,g,"Composed",true);
    if (!baked || baked->first(Op::PBR) || baked->first(Op::Custom) ||
        baked->first(Op::Color)->values[0]!=.75f) return fail("Wrong PS1 material preview");
    fn->values[0]=.75f;
    if (!files.save(child,"ColorMix")) return fail("Cannot save next version of child graph");
    session.reset();
    plan=session.material(files,g,"Composed",false);
    if (!plan || !preview.update(*plan,true,false) || pixels==preview.rgba)
        return fail("Dependent shader preview did not change");
    auto backup=readDocumentFile(material);
    g.get(mix)->reference="Composed";
    if (files.save(parent,"Composed") || readDocumentFile(material)!=backup)
        return fail("Graph saved recursive subgraphs");
    g.get(mix)->reference="../escaped";
    if (Document::encode(g,{})) return fail("Subgraph accepted a path");
    g.get(mix)->reference="Missing";
    if (files.save(parent,"Composed")) return fail("Missing subgraph accepted");
    auto raw=root/"assets/materials/Raw.mat";
    const auto content=R"({"r":0.25,"texture":"textures/wood.png"})";
    if (!Alpha::Engine::createDocumentFile(raw,content)) return fail("Material fixture creation failed");
    auto fresh=files.fromMaterial(raw);
    if (!fresh || fresh->name=="Raw" || fresh->graph.texture!="textures/wood.png" ||
        !files.save(*fresh,"NewGraph") || readDocumentFile(raw).value_or("")!=content)
        return fail("Material seeding overwrote the source");
    auto texture=readDocumentFile(root/"assets/materials/NewGraph.mat.ps1.json");
    if (!texture || !texture->contains("textures/wood.png")) return fail("Fixed material lost its albedo");
    return {};
}
}
