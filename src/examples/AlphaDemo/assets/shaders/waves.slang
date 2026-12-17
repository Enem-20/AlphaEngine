#include "AlphaEngine.slangh"

uniform float3x3 palette;
uniform float weights[3];
uniform float3 eye;
uniform float time;

struct VertexAttributes {
    float2 current;
};

void deform(inout float3 p, inout float3 n, inout float2 uv, VertexAttributes extra) {
    float3 kx = float3(0.82, -1.76, 2.68);
    float3 kz = float3(1.65, 2.24, 3.30);
    float3 drift = float3(extra.current, extra.current.x - extra.current.y);
    float3 phase = p.x * kx + p.z * kz + drift - time * float3(1.72, 2.34, 2.96);
    float3 amplitude = float3(weights[0], weights[1], weights[2]);
    p.y += dot(amplitude, sin(phase));
    float3 slope = amplitude * cos(phase);
    n = normalize(float3(-dot(kx, slope), 1, -dot(kz, slope)));
}

float4 shade(float2 uv, float4 tint) {
    float3 p = alphaPosition;
    float3 view = normalize(eye - p);
    float3 n = normalize(alphaNormal);
    float2 fine = float2(9.4 * p.x + 17.2 * p.z, 7.6 * p.x - 22.3 * p.z);
    fine += float2(1.9, -3.5) * p.y - float2(3.8, -4.6) * time;
    n.xz += 0.065 * smoothstep(0.1, 0.4, view.y) * cos(fine + 1.8 * sin(fine.yx * 0.53));
    n = normalize(n);

    float crest = smoothstep(-0.15, 0.22, p.y + 0.18 * n.z - 0.08 * n.x);
    float fresnel = pow(1.0 - saturate(dot(n, view)), 3.0);
    float3 sea = lerp(palette[0], palette[1], saturate(crest * 1.25));
    sea = lerp(sea, palette[2], 0.83 * crest * crest);
    float3 sky = lerp(float3(0.12, 0.62, 0.85), float3(0.87, 0.94, 1.0), fresnel);
    sea = lerp(sea, sky, fresnel * 0.65);

    float3 sun = normalize(float3(-0.12, 0.21, -1));
    float glint = saturate(dot(n, normalize(sun + view)));
    float glow = pow(glint, 32.0);
    float core = pow(glint, 420.0);
    sea += float3(1.0, 0.61, 0.21) * glow * 0.54;
    sea += float3(1.0, 0.92, 0.68) * core * 1.8;
    return tint * float4(sea, 1);
}
