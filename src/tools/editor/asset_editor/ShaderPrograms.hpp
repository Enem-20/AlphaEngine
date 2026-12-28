#pragma once
#include "ShaderGraph.hpp"

namespace Editor::Shaders {
struct Programs {
    static constexpr Text header = "#include \"AlphaEngine.slangh\"\n";
    static constexpr Text lighting = R"(
float3 graphSafe(float3 v) {
    return v * rsqrt(max(dot(v,v), 1e-10));
}
float4 graphBRDF(float4 base, float4 p, float3 n, float3 v, float3 delta) {
    float3 l = graphSafe(delta);
    float3 h = graphSafe(v+l);
    float nl = saturate(dot(n,l));
    float nv = max(0.001, saturate(dot(n,v)));
    float nh = saturate(dot(n,h));
    float vh = saturate(dot(v,h));
    float r = clamp(p.x,0.045,1.0);
    float a2 = r*r*r*r;
    float d = 1.0 + nh*nh*(a2-1.0);
    float D = a2 / max(3.14159265*d*d,1e-7);
    float k = (r+1.0)*(r+1.0)/8.0;
    float G = nl/(nl*(1.0-k)+k) * nv/(nv*(1.0-k)+k);
    float3 al = pow(max(0.0,base.rgb),2.2);
    float metal = saturate(p.y);
    float3 f0 = lerp(float3(0.04,0.04,0.04),al,metal);
    float3 F = f0 + (1.0-f0)*pow(1.0-vh,5.0);
    float3 diffuse = al*(1.0-F)*(1.0-metal)/3.14159265;
    float3 direct = (diffuse + D*G*F/max(4.0*nl*nv,0.0001)) * nl*p.w*36.0/max(dot(delta,delta),0.01);
    return float4(pow(max(0.0,direct+al*p.z),1.0/2.2),base.a);
}
)";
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
    static std::string pass(Op kind) {
        std::string code(header);
        if (kind == Op::Bloom) code += "Sampler2D glow;\n";
        code += "float4 shade(float2 uv, float4 p) {\n";
        if (kind == Op::Depth)
            return code +
                   "    float z = saturate(1.0 / (32.0 * alphaFragCoord.w));\n    return float4(z,z,z,1.0);\n}\n";
        code += "    float4 c = albedo.Sample(uv);\n";
        switch (kind) {
        case Op::Bright:
            code += "    c.rgb *= smoothstep(p.x,p.x+p.y,max(c.r,max(c.g,c.b)));\n";
            break;
        case Op::Blur:
            code += R"(    float2 d = fwidth(uv)*p.xy;
    c = 0.375*c + 0.25*(albedo.Sample(uv+d)+albedo.Sample(uv-d))
        + 0.0625*(albedo.Sample(uv+2.0*d)+albedo.Sample(uv-2.0*d));
)";
            break;
        case Op::Bloom:
            code += "    c.rgb += glow.Sample(uv).rgb*p.x;\n";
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
    float3 a = albedo.Sample(uv+float2(d.x,0)).rgb;
    float3 b = albedo.Sample(uv-float2(d.x,0)).rgb;
    float3 e = albedo.Sample(uv+float2(0,d.y)).rgb;
    float3 f = albedo.Sample(uv-float2(0,d.y)).rgb;
    float3 l = float3(0.2126,0.7152,0.0722);
    float dx = abs(dot(a-b,l));
    float dy = abs(dot(e-f,l));
    c.rgb = lerp(c.rgb,0.5*(dx>dy ? e+f : a+b),p.y*smoothstep(p.x,p.x*2.0,max(dx,dy)));
)";
            break;
        default:
            break;
        }
        return code + "    return c;\n}\n";
    }
    static std::string expression(const Node& n) {
        auto a = "v" + std::to_string(n.inputs[0]), b = "v" + std::to_string(n.inputs[1]);
        auto p = "param" + std::to_string(n.id);
        switch (n.op) {
        case Op::Color:
            return p;
        case Op::Tint:
            return "tint";
        case Op::Texture:
            return "albedo.Sample(uv)";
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
        case Op::Blend:
            return "lerp(" + a + "," + b + "," + p + ".x)";
        case Op::Invert:
            return "float4(1.0-" + a + ".rgb," + a + ".a)";
        case Op::Clamp:
            return "saturate(" + a + ")";
        case Op::Fresnel:
            return a + "+float4(1,1,1,0)*" + p + ".y*pow(1.0-saturate(dot(N,V))," + p + ".x)";
        case Op::PBR:
            return "graphBRDF(" + a + "," + p + ",N,V,delta)";
        case Op::Shadow:
            return "graphShadow(" + a + ",delta,graphLight.w," + p + ")";
        default:
            return a;
        }
    }
};
}
