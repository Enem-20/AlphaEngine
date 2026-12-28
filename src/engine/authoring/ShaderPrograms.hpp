#pragma once
#include <Alpha/Engine/Authoring/ShaderGraph.hpp>
#include <charconv>

namespace Alpha::Engine::Authoring::Shaders {
struct Programs {
    static constexpr Text header = "#include \"AlphaEngine.slangh\"\n";
    static constexpr Text lighting = "#include \"GraphLighting.slangh\"\n";
    static constexpr Text visibility = R"(
float4 graphShadow(float4 c, float3 delta, float factor, float4 settings) {
    float2 tc = 0.5 + float2(-delta.x,delta.y)*factor/max(delta.z,0.001);
    float visibility = 0.0;
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        float depth = albedo.Sample(tc+float2(x,y)*(settings.y/1024.0)).r;
        visibility += step(delta.z/32.0-settings.x,depth)/9.0;
    }
    bool inside = delta.z > 0.05 && delta.z < 32.0 && all(tc >= 0.0) && all(tc <= 1.0);
    return float4(c.rgb * (inside ? lerp(1.0,visibility,settings.z) : 1.0), c.a);
}
)";
    // RGBD encodes bright opaque fragments on the same UNORM targets used by legacy devices.
    static constexpr Text rgbd = R"(
float4 graphPack(float4 c) {
    float peak = max(max(c.r,c.g),max(c.b,1.0));
    float d = max(1.0, floor(255.0/peak))/255.0;
    return float4(max(c.rgb,0.0)*d,d);
}
float4 graphUnpack(float4 c) {
    return float4(c.rgb/max(c.a,1.0/255.0),1.0);
}
)";
    static constexpr Text ao = R"(
    float center = cameraDepth.Sample(uv).r * 32.0;
    float2 radius = fwidth(uv)*p.x;
    float occlusion = 0;
    for(int i = 0; i < 12; ++i) {
        float angle = float(i)*2.39996323;
        float2 xy = uv + float2(cos(angle),sin(angle))*radius*sqrt((float(i)+0.5)/12.0);
        float delta = center-cameraDepth.Sample(saturate(xy)).r*32.0;
        float weight = smoothstep(p.z,p.z+0.02,delta) * (1.0-smoothstep(p.y*0.25,p.y,abs(delta)));
        occlusion += weight;
    }
    c.rgb *= (center > 0 && center < 31.999) ? saturate(1.0 - p.w*occlusion/12.0) : 1.0;
)";
    static std::string pass(Op kind, bool hdr = false) {
        std::string code(header);
        if (kind == Op::Bloom) code += "Sampler2D glow;\n";
        if (kind == Op::Occlusion) code += "Sampler2D cameraDepth;\n";
        if (hdr) code += rgbd;
        code += "float4 imageAt(float2 uv) { return ";
        code += hdr ? "graphUnpack(albedo.Sample(uv)); }\n" : "albedo.Sample(uv); }\n";
        code += "float4 shade(float2 uv, float4 p) {\n";
        if (kind == Op::Depth)
            return code +
                   "    float z = saturate(1.0 / (32.0 * alphaFragCoord.w));\n    return float4(z,z,z,1.0);\n}\n";
        code += "    float4 c = imageAt(uv);\n";
        switch (kind) {
        case Op::Bright:
            code += "    c.rgb *= smoothstep(p.x,p.x+p.y,max(c.r,max(c.g,c.b)));\n";
            break;
        case Op::Blur:
            code += R"(    float2 d = fwidth(uv)*p.xy;
    c = 0.375*c + 0.25*(imageAt(uv+d)+imageAt(uv-d))
        + 0.0625*(imageAt(uv+2.0*d)+imageAt(uv-2.0*d));
)";
            break;
        case Op::Bloom:
            code += hdr ? "    c.rgb += graphUnpack(glow.Sample(uv)).rgb*p.x;\n"
                        : "    c.rgb += glow.Sample(uv).rgb*p.x;\n";
            break;
        case Op::Occlusion:
            code += ao;
            break;
        case Op::Exposure:
            code += "    c.rgb *= exp2(p.x);\n";
            break;
        case Op::Grade:
            code += R"(    float y = dot(c.rgb,float3(0.2126,0.7152,0.0722));
    c.rgb = (lerp(float3(y,y,y),c.rgb,p.y)-0.5)*p.x+0.5+float3(0.12,0,-0.12)*p.z;
)";
            break;
        case Op::Vignette:
            code += "    c.rgb *= 1.0-p.x*smoothstep(p.y,0.71,length(uv-0.5));\n";
            break;
        case Op::Tone:
            code += R"(    float3 x = max(0.0,c.rgb*p.x);
    c.rgb = saturate((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14));
)";
            break;
        case Op::Antialias:
            code += R"(    float2 d = fwidth(uv);
    float3 a = imageAt(uv+float2(d.x,0)).rgb;
    float3 b = imageAt(uv-float2(d.x,0)).rgb;
    float3 e = imageAt(uv+float2(0,d.y)).rgb;
    float3 f = imageAt(uv-float2(0,d.y)).rgb;
    float3 l = float3(0.2126,0.7152,0.0722);
    float dx = abs(dot(a-b,l));
    float dy = abs(dot(e-f,l));
    c.rgb = lerp(c.rgb,0.5*(dx>dy ? e+f : a+b),p.y*smoothstep(p.x,p.x*2.0,max(dx,dy)));
)";
            break;
        default:
            break;
        }
        return code + (hdr && kind != Op::Screen ? "    return graphPack(c);\n}\n" : "    return c;\n}\n");
    }
    static std::string expression(const Node& n, const Graph& graph, bool shadow) {
        auto a = "v" + std::to_string(n.inputs[0]), b = "v" + std::to_string(n.inputs[1]);
        auto p = "param" + std::to_string(n.id);
        switch (n.op) {
        case Op::Literal: {
            std::string text="float4(";
            for (auto channel : n.values) {
                char buffer[48];
                auto end=std::to_chars(buffer,buffer+sizeof(buffer),channel,std::chars_format::scientific).ptr;
                text.append(buffer,end);
                text+=',';
            }
            text.back()=')';
            return text;
        }
        case Op::Parameter:
        case Op::Color:
            return p;
        case Op::Tint:
            return "tint";
        case Op::Texture:
            return shadow ? (graph.texture.empty() ? "float4(1,1,1,1)" : "baseMap.Sample(uv)") : "albedo.Sample(uv)";
        case Op::UV:
            return "float4(uv,0.0,1.0)";
        case Op::Normal:
            return "float4(normalize(alphaNormal)*0.5+0.5,1.0)";
        case Op::Checker:
            return "lerp(" + a + "," + b + ",frac(dot(floor(uv*" + p + ".x),float2(0.5,0.5)))*2.0)";
        case Op::Add:
            return a + "+" + b;
        case Op::Multiply:
            return a + "*" + b;
        case Op::Subtract: return a+"-"+b;
        case Op::Divide: return a+"*sign("+b+")/max(abs("+b+"),0.00001)";
        case Op::Minimum: return "min("+a+","+b+")";
        case Op::Maximum: return "max("+a+","+b+")";
        case Op::Absolute: return "abs("+a+")";
        case Op::Sine: return "sin("+a+")";
        case Op::Cosine: return "cos("+a+")";
        case Op::Fraction: return "frac("+a+")";
        case Op::Power: return "pow(clamp(abs("+a+"),0.00001,100.0),clamp("+b+",-4.0,4.0))";
        case Op::Root: return "sqrt(max("+a+",0.0))";
        case Op::Dot: return "float4(1,1,1,1)*dot("+a+","+b+")";
        case Op::Blend:
            return "lerp(" + a + "," + b + "," + p + ".x)";
        case Op::Invert:
            return "float4(1.0-" + a + ".rgb," + a + ".a)";
        case Op::Clamp:
            return "saturate(" + a + ")";
        case Op::Fresnel:
            return a + "+float4(1,1,1,0)*" + p + ".y*pow(1.0-saturate(dot(N,V))," + p + ".x)";
        case Op::PBR:
            return "graphBRDF(" + a + ",float4(" +
                   (graph.maps[Graph::Roughness].empty() ? p + ".x" : "roughnessMap.Sample(uv).r") + "," +
                   (graph.maps[Graph::Metallic].empty() ? p + ".y" : "metallicMap.Sample(uv).r") + "," + p + ".zw),N,V,delta)";
        case Op::Shadow:
            return "sceneInput_graphShadow.x > 0.5 ? graphShadow(" + a + ",delta,graphLight.w," + p + ") : " + a;
        default:
            return a;
        }
    }
};
}
