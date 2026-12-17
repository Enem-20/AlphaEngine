#include "AlphaEngine.slangh"

struct Glow {
    float3 glowColor;
    float strength;
};

uniform Glow glow;
uniform float phase;
uniform float tilt;

float4 shade(float2 uv, float4 tint) {
    float4 gem = albedo.Sample(uv) * tint;
    float center = 0.5 + 0.85 * sin(phase);
    float distanceToLight = abs(uv.x + (uv.y - 0.5) * tilt - center);
    float highlight = 1.0 - smoothstep(0.01, 0.16, distanceToLight);
    gem.rgb += glow.glowColor * (highlight * glow.strength);
    return gem;
}
