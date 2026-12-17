#include "AlphaEngine.slangh"

float4 shade(float2 uv, float4 params) {
    float2 d = 0.25 * fwidth(uv);
    float3 rgb = (albedo.Sample(uv - d).rgb + albedo.Sample(uv + d).rgb +
        albedo.Sample(uv + float2(d.x, -d.y)).rgb + albedo.Sample(uv + float2(-d.x, d.y)).rgb) * 0.25;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    return float4(rgb * smoothstep(params.x, params.y, peak), 1.0);
}
