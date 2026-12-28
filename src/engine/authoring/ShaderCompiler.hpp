#pragma once
#include <Alpha/Engine/Authoring/ShaderPrograms.hpp>
#include <Alpha/Engine/Authoring/ShaderSubgraphs.hpp>
#include <Alpha/Engine/Authoring/ShaderFallback.hpp>
#include <Alpha/Engine/MaterialDocument.hpp>
#include <numbers>
#include <map>

namespace Alpha::Engine::Authoring::Shaders {
using Alpha::Json::Array;
using Alpha::Json::Codec;
using Alpha::Json::Object;
using Alpha::Json::Value;
inline Array values(const Vector& v) {
    return {double(v[0]), double(v[1]), double(v[2]), double(v[3])};
}
struct ShaderCompiler {
    using Files = std::map<std::string, std::string>;
    static Vector light(const Graph& g) {
        auto scene = g.first(Op::Scene);
        auto config = scene && scene->inputs[0] ? g.get(scene->inputs[0]) : nullptr;
        auto result = config ? config->values : spec(Op::Depth).defaults;
        result[3] = .5f / std::tan(result[3] * std::numbers::pi_v<float> / 360);
        return result;
    }
    static Status material(const Graph& g, const Graph::Order& sorted, const std::string& name, Files& files) {
        auto has = [&](Op op) { return std::ranges::any_of(sorted, [&](int id) { return g.get(id)->op == op; }); };
        const bool shadow = has(Op::Shadow), lit = has(Op::PBR), normal = has(Op::Fresnel) || lit;
        if (shadow && (!g.first(Op::Scene) || !g.first(Op::Scene)->inputs[0]))
            return fail("Connect a shadow map to Scene in Render Graph");
        Object params;
        std::string slang(Programs::header);
        auto uniform = [&](const std::string& key, Vector value) {
            slang += "uniform float4 " + key + ";\n";
            params[key] = values(value);
        };
        auto sampler = [&](const std::string& key, const std::string& asset) {
            slang += "Sampler2D " + key + ";\n";
            params[key] = asset;
        };
        if (lit)
            for (unsigned i = 0; i < Graph::MapCount; ++i)
                if (!g.maps[i].empty()) sampler(std::string(Graph::samplers[i]), g.maps[i]);
        if (shadow && has(Op::Texture) && !g.texture.empty()) sampler("baseMap", g.texture);
        if (shadow) uniform("sceneInput_graphShadow", {});
        if (normal || shadow) {
            uniform("sceneWorldX", {g.scale[0],0,0,g.origin[0]});
            uniform("sceneWorldY", {0,g.scale[1],0,g.origin[1]});
            uniform("sceneWorldZ", {0,0,g.scale[2],g.origin[2]});
        }
        if (normal) uniform("sceneEye", g.eye);
        if (lit || shadow) uniform("graphLight", light(g));
        for (int id : sorted) {
            auto& n = *g.get(id);
            if (!spec(n.op).labels[0].empty()) uniform("param" + std::to_string(id), n.values);
        }
        if (g.hdr) slang += Programs::rgbd;
        if (normal) slang += Programs::lighting;
        if (shadow) slang += Programs::visibility;
        slang += "float4 shade(float2 uv, float4 tint) {\n";
        if (normal || shadow) slang += R"(    float4 local = float4(alphaPosition, 1.0);
    float3 world = float3(dot(sceneWorldX,local),dot(sceneWorldY,local),dot(sceneWorldZ,local));
)";
        if (normal) {
            slang += R"(    float3 x = float3(sceneWorldX.x,sceneWorldY.x,sceneWorldZ.x);
    float3 y = float3(sceneWorldX.y,sceneWorldY.y,sceneWorldZ.y);
    float3 z = float3(sceneWorldX.z,sceneWorldY.z,sceneWorldZ.z);
    float3 N = graphSafe(cross(y,z)*alphaNormal.x + cross(z,x)*alphaNormal.y + cross(x,y)*alphaNormal.z);
    if (dot(cross(x,y),z)<0) N = -N;
    float3 V = graphSafe(sceneEye.xyz-world);
)";
            if (lit && !g.maps[Graph::Normal].empty())
                slang += "    N = graphNormal(N,world,uv,normalMap.Sample(uv).xyz);\n";
        }
        if (lit || shadow) slang += "    float3 delta = graphLight.xyz-world;\n";
        for (int id : sorted) {
            auto& n = *g.get(id);
            slang += n.op == Op::Material ? "    return " : "    float4 v" + std::to_string(id) + " = ";
            const auto expression = Programs::expression(n, g, shadow);
            slang += (n.op == Op::Material && g.hdr ? "graphPack(" + expression + ")" : expression) + ";\n";
        }
        auto path = "shaders/" + name + ".slang";
        files[path] = slang + "}\n";
        Object doc{{"shader", path}, {"blend", "opaque"}, {"parameters", std::move(params)}};
        if (has(Op::Texture) && !shadow && !g.texture.empty()) doc["texture"] = g.texture;
        if (auto s = Alpha::Engine::MaterialDocument::fromJson(doc); !s) return fail(s.error());
        auto data = Codec{}.serialize(doc);
        if (!data) return fail(data.error());
        files["materials/" + name + ".mat"] = *data + "\n";
        auto reduced=Fallback::bake(g,sorted);
        auto& rgba=reduced.color;
        Object fixed{{"r",double(rgba[0])},{"g",double(rgba[1])},{"b",double(rgba[2])},
                     {"a",double(rgba[3])},{"blend",rgba[3]<1 ? "alpha" : "opaque"}};
        if (!reduced.texture.empty()) fixed["texture"]=reduced.texture;
        auto fallback=Codec{}.serialize(fixed);
        if (!fallback) return fail(fallback.error());
        files["materials/"+name+".mat.ps1.json"]=*fallback+"\n";
        return {};
    }
    static Status passes(const Graph& g, const Graph::Order& sorted, const std::string& name, Files& files) {
        Array passes;
        if (std::ranges::any_of(sorted, [&](int id) { return g.get(id)->op == Op::Occlusion; })) {
            auto source = "shaders/" + name + "_CameraDepth.slang";
            files[source] = Programs::pass(Op::Depth);
            passes.emplace_back(Object{{"name","CameraDepth"}, {"type","depth"}, {"target","cameraDepth"}, {"shader", source}});
        }
        auto target = [&](int id) {
            auto op = g.get(id)->op;
            if (op == Op::Screen) return std::string("screen");
            if (op == Op::Depth) return std::string("graphShadow");
            return "image" + std::to_string(id);
        };
        for (int id : sorted) {
            const auto& n = *g.get(id);
            auto op = n.op;
            auto label = std::string(spec(op).name) + std::to_string(id);
            std::erase(label, ' ');
            Object pass{{"name", label}, {"target", target(id)}};
            if (op != Op::Scene && (op != Op::Screen || g.hdr)) {
                auto relative = "shaders/" + name + "_" + label + ".slang";
                pass["shader"] = relative;
                files[relative] = Programs::pass(op, g.hdr && op != Op::Depth);
            }
            if (op == Op::Depth) {
                auto& v = n.values;
                pass["type"] = "depth";
                pass["resolution"] = Array{1024, 1024};
                pass["camera"] = Object{{"position", Array{double(v[0]), double(v[1]), double(v[2])}},
                                        {"verticalFov", double(v[3])}};
            } else if (op == Op::Scene) {
                pass["type"] = "scene";
                if (n.inputs[0]) pass["textures"] = Array{target(n.inputs[0])};
            } else {
                pass["type"] = "fullscreen";
                if (op == Op::Occlusion)
                    pass["inputs"] = Array{target(n.inputs[0]), "cameraDepth"};
                else if (op == Op::Bloom)
                    pass["inputs"] = Array{target(n.inputs[0]), target(n.inputs[1])};
                else
                    pass["input"] = target(n.inputs[0]);
                if (op != Op::Screen) pass["params"] = values(n.values);
                if (op == Op::Bright || op == Op::Blur) pass["scale"] = .5;
            }
            passes.emplace_back(std::move(pass));
        }
        auto profile = Codec{}.serialize(Object{{"passes", std::move(passes)}});
        if (!profile) return fail(profile.error());
        files["graphics/" + name + ".json"] = *profile + "\n";
        return {};
    }
    static Result<Files> build(const Graph& g, const std::string& name) {
        if (!Graph::validName(name)) return fail("Expected a local shader graph name");
        if (g.needsExpansion()) {
            auto resolved=Subgraphs::resolve(g);
            if (!resolved) return fail(resolved.error());
            return build(*resolved,name);
        }
        if (auto s = g.validate(); !s) return fail(s.error());
        auto surface = g.order(g.first(Op::Material)->id);
        if (!surface) return fail(surface.error());
        auto pipeline = g.order(g.first(Op::Screen)->id);
        if (!pipeline) return fail(pipeline.error());
        Files files;
        if (auto s = material(g, *surface, name, files); !s) return fail(s.error());
        if (auto s = passes(g, *pipeline, name, files); !s) return fail(s.error());
        return files;
    }
    static Result<Files> build(const Graph& graph,const std::string& name,auto&& load) {
        if (!graph.needsExpansion()) return build(graph,name);
        auto resolved=Subgraphs::resolve(graph,name,load);
        if (!resolved) return fail(resolved.error());
        return build(*resolved,name);
    }
};
}
