#pragma once
#include "ShaderPrograms.hpp"
#include <Alpha/Engine/MaterialDocument.hpp>
#include <numbers>
#include <map>

namespace Editor::Shaders {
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
        if (shadow && has(Op::Texture)) return fail("Shadow and Texture both use albedo. Choose one.");
        if (shadow && (!g.first(Op::Scene) || !g.first(Op::Scene)->inputs[0]))
            return fail("Connect a shadow map to Scene in Render Graph");
        Object params;
        std::string slang(Programs::header);
        auto uniform = [&](const std::string& key, Vector value) {
            slang += "uniform float4 " + key + ";\n";
            params[key] = values(value);
        };
        if (normal || shadow) {
            uniform("graphOrigin", g.origin);
            uniform("graphScale", g.scale);
        }
        if (normal) uniform("graphEye", g.eye);
        if (lit || shadow) uniform("graphLight", light(g));
        for (int id : sorted) {
            auto& n = *g.get(id);
            if (!spec(n.op).labels[0].empty()) uniform("param" + std::to_string(id), n.values);
        }
        if (normal) slang += Programs::lighting;
        if (shadow) slang += Programs::visibility;
        slang += "float4 shade(float2 uv, float4 tint) {\n";
        if (normal || shadow) slang += "    float3 world = graphOrigin.xyz + alphaPosition*graphScale.xyz;\n";
        if (normal)
            slang += "    float3 N = graphSafe(alphaNormal/graphScale.xyz);\n    float3 V = "
                     "graphSafe(graphEye.xyz-world);\n";
        if (lit || shadow) slang += "    float3 delta = graphLight.xyz-world;\n";
        for (int id : sorted) {
            auto& n = *g.get(id);
            slang += n.op == Op::Material ? "    return " : "    float4 v" + std::to_string(id) + " = ";
            slang += Programs::expression(n) + ";\n";
        }
        auto path = "shaders/" + name + ".slang";
        files[path] = slang + "}\n";
        Object doc{{"shader", path}, {"blend", "opaque"}, {"parameters", std::move(params)}};
        if (has(Op::Texture) && !g.texture.empty()) doc["texture"] = g.texture;
        if (auto s = Alpha::Engine::MaterialDocument::fromJson(doc); !s) return fail(s.error());
        auto data = Codec{}.serialize(doc);
        if (!data) return fail(data.error());
        files["materials/" + name + ".mat"] = *data + "\n";
        return {};
    }
    static Status passes(const Graph& g, const Graph::Order& sorted, const std::string& name, Files& files) {
        Array passes;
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
            if (op != Op::Scene && op != Op::Screen) {
                auto relative = "shaders/" + name + "_" + label + ".slang";
                pass["shader"] = relative;
                files[relative] = Programs::pass(op);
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
                if (op == Op::Bloom)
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
};
}
