#include "AlphaEngine.slangh"

Sampler2D glow;

float4 shade(float2 uv, float4 params) {
    float4 scene = albedo.Sample(uv);
    return float4(scene.rgb + glow.Sample(uv).rgb * params.x, scene.a);
}
