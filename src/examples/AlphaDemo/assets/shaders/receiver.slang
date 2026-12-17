#include "AlphaEngine.slangh"

uniform float3 lightPosition;
uniform float softness;
uniform float3 wallColor;

float4 shade(float2 uv, float4 tint) {
    float3 world = float3(20.0 * alphaPosition.xy, -2.0);
    float3 toLight = lightPosition - world;
    float2 shadowUV = 0.5 + float2(-toLight.x, toLight.y) * (0.375 / toLight.z);
    float depth = toLight.z * 0.05 - 0.003;
    float visibility = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float sampleZ = albedo.Sample(shadowUV + float2(x, y) * softness).r;
            visibility += step(depth, sampleZ) / 9.0;
        }
    }
    float falloff = exp(-0.08 * dot(world.xy, world.xy));
    return float4(wallColor * (0.1 + falloff * (0.16 + 0.84 * visibility)), 1.0) * tint;
}
